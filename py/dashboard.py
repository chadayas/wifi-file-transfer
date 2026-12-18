"""Local GTK4 dashboard for the C++ transfer server."""

import os
from pathlib import Path
import subprocess
import sys
import time
from urllib.parse import urlsplit

try:
    import gi
    gi.require_version('Gtk', '4.0')
    gi.require_version('Gdk', '4.0')
    from gi.repository import Gdk, Gio, GLib, Gtk, Pango
except (ImportError, ValueError):
    sys.exit('The dashboard requires GTK4. Install python3-gi and gir1.2-gtk-4.0.')


STYLE = b'''
window, headerbar { background: #20232b; color: #f4f6fb; }
headerbar { box-shadow: none; border: none; }
headerbar button { color: #f4f6fb; }
headerbar button:hover { background: #4a5669; }
.dashboard { padding: 10px 24px 24px; }
.heading { font-size: 21px; font-weight: bold; }
.card { background: #2a2e38; border: 1px solid #3b404e; border-radius: 16px; padding: 20px; }
.title { font-size: 16px; font-weight: bold; }
.muted { color: #b8bfce; }
.address { font-family: monospace; color: #f4f6fb; }
.status { padding: 6px 12px; border-radius: 20px; background: #393f4b; }
.online { background: #193f39; color: #82ebc5; }
.client { padding: 9px 0; border-bottom: 1px solid #404552; }
.client .name { font-weight: bold; }
.client .details { font-size: 12px; color: #b8bfce; }
.current { color: #82ebc5; }
.problem { color: #ffb1a8; }
.event { padding: 12px 0; border-bottom: 1px solid #404552; }
.event image { color: #82ebc5; }
.event.problem image { color: #ffb1a8; }
button.folder, button.copy { background: #3b4353; color: #f4f6fb; border: none; box-shadow: none; border-radius: 9px; }
button.folder { padding: 9px 16px; }
button.folder:hover, button.copy:hover { background: #4a5669; }
'''


def label(text, *classes):
    return Gtk.Label(label=text, css_classes=classes, xalign=0)


class BrowserRow(Gtk.Box):
    def __init__(self, number, name, joined):
        super().__init__(spacing=12, css_classes=['client'])
        icon = 'phone-symbolic' if name.startswith(('iPhone', 'iPad', 'Android')) else 'computer-symbolic'
        self.append(Gtk.Image(icon_name=icon, pixel_size=20))
        self.title = f'{name}  #{number}'
        self.joined = joined
        info = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4, hexpand=True)
        info.append(label(self.title, 'name'))
        self.details = label('', 'details')
        self.details.set_wrap(True)
        info.append(self.details)
        self.append(info)
        self.state = label('')
        self.append(self.state)

    def update(self, ip, last_seen, active):
        self.active = active
        self.state.set_text('Active' if active else 'Inactive')
        self.state.set_css_classes(['current' if active else 'muted'])
        self.details.set_text(f'{ip}   ·   Joined {self.joined}   ·   Last seen {last_seen}')


class Dashboard(Gtk.ApplicationWindow):
    def __init__(self, app, binary, folder):
        super().__init__(application=app, title='WiFi Transfer', default_width=880, default_height=640)
        self.folder = folder
        self.server = None
        self.set_titlebar(Gtk.HeaderBar(title_widget=Gtk.Label()))
        root = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=20, css_classes=['dashboard'])
        self.set_child(root)
        header = Gtk.Box(spacing=12)
        header.append(Gtk.Image(icon_name='network-wireless-symbolic', pixel_size=24))
        title = label('WiFi Transfer', 'heading')
        title.set_hexpand(True)
        header.append(title)
        self.status = label('Starting…', 'status')
        header.append(self.status)
        root.append(header)

        cards = Gtk.Box(spacing=16, vexpand=True)
        root.append(cards)
        connect = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12, hexpand=False, css_classes=['card'])
        cards.append(connect)
        connect.append(label('Scan to connect', 'title'))
        connect.append(label('Use a phone on the same Wi-Fi.', 'muted'))
        self.qr = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, halign=Gtk.Align.CENTER,
                          valign=Gtk.Align.CENTER, vexpand=True, width_request=245)
        connect.append(self.qr)
        address = Gtk.Box(spacing=8)
        self.url = label('', 'address')
        self.url.set_selectable(True)
        self.url.set_hexpand(True)
        address.append(self.url)
        self.copy = Gtk.Button(icon_name='edit-copy-symbolic', tooltip_text='Copy URL',
                               sensitive=False, css_classes=['copy'])
        self.copy.connect('clicked', lambda _: self.get_clipboard().set(self.url.get_text()))
        address.append(self.copy)
        connect.append(address)

        right = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=16, hexpand=True)
        cards.append(right)
        clients = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, css_classes=['card'])
        right.append(clients)
        summary = Gtk.Box(spacing=10)
        heading = label('Browser sessions', 'title')
        heading.set_hexpand(True)
        summary.append(heading)
        self.count = label('0 active', 'current')
        summary.append(self.count)
        clients.append(summary)
        self.clients = {}
        self.client_list = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.empty = label('Waiting for a browser to open the transfer page…', 'muted')
        self.empty.set_wrap(True)
        self.client_list.append(self.empty)
        clients.append(Gtk.ScrolledWindow(child=self.client_list, min_content_height=124,
                                          hscrollbar_policy=Gtk.PolicyType.NEVER))

        activity = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10, vexpand=True, css_classes=['card'])
        right.append(activity)
        activity.append(label('Live activity', 'title'))
        self.log = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.rows = self.log.observe_children()
        activity.append(Gtk.ScrolledWindow(child=self.log, vexpand=True, hscrollbar_policy=Gtk.PolicyType.NEVER))
        open_folder = Gtk.Button(label='Open downloads folder', css_classes=['folder'])
        open_folder.connect('clicked', self.open_folder)
        activity.append(open_folder)

        # A dedicated pipe keeps protocol messages separate from terminal diagnostics.
        read_fd, write_fd = os.pipe()
        self.events = Gio.DataInputStream.new(Gio.UnixInputStream.new(read_fd, True))
        launcher = Gio.SubprocessLauncher.new(Gio.SubprocessFlags.STDOUT_SILENCE)
        launcher.take_fd(write_fd, 3)
        try:
            self.server = launcher.spawnv([binary, '--dashboard-child'])
        except GLib.Error as exc:
            self.stopped(exc.message)
            return
        self.connect('close-request', self.close_server)
        self.events.read_line_async(GLib.PRIORITY_DEFAULT, None, self.on_event)

    def close_server(self, *_):
        if self.server:
            self.server.force_exit()
            self.server.wait(None)
            self.server = None
        return False

    def stopped(self, reason):
        self.close_server()
        self.status.set_text('Server stopped')
        for row in self.clients.values():
            self.client_list.remove(row)
        self.clients.clear()
        self.count.set_text('0 active')
        self.empty.set_text('No server connection')
        self.empty.set_visible(True)
        self.status.set_css_classes(['status', 'problem'])
        self.copy.set_sensitive(False)
        self.url.set_text('')
        if self.qr.get_first_child():
            self.qr.remove(self.qr.get_first_child())
        self.qr.append(label('Server unavailable', 'muted'))
        self.add_event('error', reason)

    def on_event(self, stream, result):
        line, _ = stream.read_line_finish(result)
        if not self.server:
            return
        if not line:
            self.stopped('Server process ended')
            return
        kind, message = line.decode(errors='replace').split('\t', 1)
        if kind == 'failed':
            self.stopped(message)
            return
        if kind == 'client':
            self.update_client(message)
        elif kind == 'ready':
            self.status.set_text('●  Server running')
            self.status.set_css_classes(['status', 'online'])
            self.url.set_text(message)
            self.copy.set_sensitive(True)
            self.add_event(kind, f'Web server listening on port {urlsplit(message).port}')
            self.show_qr(message)
        else:
            self.add_event(kind, message)
        stream.read_line_async(GLib.PRIORITY_DEFAULT, None, self.on_event)

    def update_client(self, message):
        action, number, first, last, ip, name = message.split(' ', 5)
        if action == 'removed':
            self.client_list.remove(self.clients.pop(number))
        else:
            if action == 'joined':
                joined = time.strftime('%H:%M:%S', time.localtime(int(first)))
                self.clients[number] = BrowserRow(number, name, joined)
            row = self.clients[number]
            last_seen = time.strftime('%H:%M:%S', time.localtime(int(last)))
            row.update(ip, last_seen, action != 'inactive')
            if action == 'seen':
                return
            if action != 'joined':
                self.client_list.remove(row)
            if row.active:
                self.client_list.prepend(row)
            else:
                self.client_list.append(row)
            self.add_event('client', f'{row.title} {action}')
        self.empty.set_visible(not self.clients)
        active = sum(row.active for row in self.clients.values())
        self.count.set_text(f'{active} active')

    def show_qr(self, url):
        if urlsplit(url).hostname == 'localhost':
            self.qr.append(label('No LAN address found', 'muted'))
            return
        try:
            png = subprocess.check_output(['qrencode', '-s', '7', '-o', '-', url])
            texture = Gdk.Texture.new_from_bytes(GLib.Bytes.new(png))
            self.qr.append(Gtk.Picture(paintable=texture, can_shrink=False))
        except FileNotFoundError:
            self.qr.append(label('Install qrencode and restart\nto show a QR code.', 'muted'))
        except (subprocess.CalledProcessError, GLib.Error):
            self.qr.append(label('QR unavailable. Use the URL.', 'muted'))

    def add_event(self, kind, text):
        icons = {'visit': 'web-browser-symbolic', 'client': 'system-users-symbolic', 'saved': 'folder-download-symbolic',
                 'upload': 'go-up-symbolic', 'sent': 'mail-send-symbolic', 'error': 'dialog-warning-symbolic'}
        row = Gtk.Box(spacing=10, css_classes=['event'])
        if kind == 'error':
            row.add_css_class('problem')
        row.append(Gtk.Image(icon_name=icons.get(kind, 'network-server-symbolic')))
        message = label(text)
        message.set_wrap(True)
        message.set_wrap_mode(Pango.WrapMode.WORD_CHAR)
        message.set_hexpand(True)
        row.append(message)
        row.append(label(time.strftime('%H:%M:%S'), 'muted'))
        self.log.prepend(row)
        if self.rows.get_n_items() > 100:
            self.log.remove(self.log.get_last_child())

    def open_folder(self, _):
        try:
            self.folder.mkdir(parents=True, exist_ok=True)
            Gio.AppInfo.launch_default_for_uri(self.folder.as_uri(), None)
        except (OSError, GLib.Error) as exc:
            self.add_event('error', f'Could not open downloads: {exc}')


def activate(app):
    css = Gtk.CssProvider()
    css.load_from_data(STYLE)
    Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
    Dashboard(app, sys.argv[1], Path(sys.argv[2]).resolve()).present()


if __name__ == '__main__':
    app = Gtk.Application(application_id='local.wifitransfer.Dashboard', flags=Gio.ApplicationFlags.NON_UNIQUE)
    app.connect('activate', activate)
    sys.exit(app.run(sys.argv[:1]))
