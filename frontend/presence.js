(() => {
    // A session cookie shares presence across tabs and survives form navigation.
    // This is a display identifier, not a credential for file access.
    const readId = () => document.cookie.match(/(?:^|;\s*)wifi_presence=([a-f0-9]{32})(?:;|$)/)?.[1];
    let id = readId();
    if (!id) {
        const bytes = crypto.getRandomValues(new Uint8Array(16));
        id = Array.from(bytes, b => b.toString(16).padStart(2, '0')).join('');
        document.cookie = `wifi_presence=${id}; Path=/; SameSite=Strict`;
    }

    let pending = false;
    async function heartbeat() {
        if (pending) return;
        pending = true;
        const controller = new AbortController();
        const timeout = setTimeout(() => controller.abort(), 4000);
        try {
            await fetch('/heartbeat', {
                method: 'POST',
                headers: { 'X-Wifi-Session': readId() || id },
                signal: controller.signal
            });
        } catch {
            // A lost connection should not interrupt file selection or submission.
        } finally {
            clearTimeout(timeout);
            pending = false;
        }
    }

    heartbeat();
    setInterval(heartbeat, 5000);
    window.addEventListener('pageshow', event => {
        if (event.persisted) heartbeat();
    });
    document.addEventListener('visibilitychange', () => {
        if (!document.hidden) heartbeat();
    });
})();
