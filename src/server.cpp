#include "inc/server.hpp"
#include "inc/mdns.hpp"
#include "inc/receiver.hpp"
#include <fstream>
#include <sstream>
#include <random>
#include <netdb.h>
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <filesystem>
#include <cstring>
#include <poll.h>
#include <strings.h>

namespace {
	std::string_view header_value(std::string_view headers, std::string_view name){
		while (!headers.empty()){
			auto end = headers.find("\r\n");
			auto line = headers.substr(0, end);
			if (line.size() > name.size() && line[name.size()] == ':' &&
			    strncasecmp(line.data(), name.data(), name.size()) == 0){
				line.remove_prefix(name.size() + 1);
				auto start = line.find_first_not_of(" \t");
				if (start == line.npos) return {};
				return line.substr(start, line.find_last_not_of(" \t") - start + 1);
			}
			if (end == headers.npos) break;
			headers.remove_prefix(end + 2);
		}
		return {};
	}

	void report_presence(const SharedState& shared, std::string_view action, const BrowserSessions::Client& client){
		if (shared.dashboard){
			// Send a public display number, never the browser's session key.
			shared.report("client", std::string(action) + " " + std::to_string(client.number) + " " +
				std::to_string(client.joined) + " " + std::to_string(client.last_seen) + " " +
				client.ip + " " + client.label);
		} else if (action != "seen" && action != "removed"){
			std::cout << "[CLIENT] #" << client.number << " " << client.label << " ("
			          << client.ip << ") " << action << std::endl;
		}
	}

	std::string transfer_url(){
		auto ip = get_ip();
		if (ip.empty()) ip = "localhost";
		return "http://" + ip + ":" + std::to_string(TCP_PORT);
	}

	void print_transfer_url(){
		auto url = transfer_url();
		if (url.find("://localhost:") != std::string::npos){
			std::cout << "No LAN IPv4 address found. Open " << url << std::endl;
			return;
		}
		std::cout << "\n" << url << std::endl;
		if (!isatty(STDOUT_FILENO)) return;

		char program[] = "qrencode";
		char type[] = "--type=ANSIUTF8";
		char* args[] = {program, type, url.data(), nullptr};
		pid_t pid;
		int error = posix_spawnp(&pid, program, nullptr, nullptr, args, environ);
		if (error == ENOENT){
			std::cout << "Install qrencode to show a QR code in this terminal.\n";
			return;
		}
		if (!error){
			int status;
			pid_t result;
			do {
				result = waitpid(pid, &status, 0);
			} while (result < 0 && errno == EINTR);
			if (result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0) return;
		}
		std::cerr << "Could not display QR code. Use the URL above.\n";
	}

	sockaddr_in make_server(){
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_port = htons(TCP_PORT);
		a.sin_addr.s_addr = INADDR_ANY;
		return a;
	}

	std::string mac_vendor_lookup(const std::string& mac){
		// Common vendors - uppercase, colon-separated format expected
		std::string oui = mac.substr(0, 8);

		for (auto& c : oui) c = std::toupper(c);

		if (oui == "00:50:56" || oui == "00:0C:29" || oui == "00:15:5D") return "VMware";
		if (oui == "08:00:27") return "VirtualBox";
		if (oui.substr(0,2) == "00" || oui.substr(0,2) == "02") {
			// Check Microsoft OUIs
			if (oui == "00:15:5D" || oui == "00:1D:D8" || oui == "00:12:5A" ||
			    oui == "00:03:FF" || oui == "00:0D:3A" || oui == "28:18:78" ||
			    oui == "60:45:BD" || oui == "7C:1E:52" || oui == "98:5F:D3" ||
			    oui == "C8:3F:26" || oui == "DC:B4:C4") return "Microsoft";
		}
		// Apple
		if (oui == "00:03:93" || oui == "00:0A:95" || oui == "00:0D:93" ||
		    oui == "00:1C:B3" || oui == "00:1E:C2" || oui == "00:25:BC" ||
		    oui == "3C:15:C2" || oui == "3C:E0:72" || oui == "40:6C:8F" ||
		    oui == "44:2A:60" || oui == "60:F8:1D" || oui == "68:DB:CA" ||
		    oui == "70:DE:E2" || oui == "78:31:C1" || oui == "78:CA:39" ||
		    oui == "7C:D1:C3" || oui == "8C:85:90" || oui == "9C:20:7B" ||
		    oui == "A4:5E:60" || oui == "AC:BC:32" || oui == "B8:E8:56" ||
		    oui == "C8:69:CD" || oui == "D0:03:4B" || oui == "F0:18:98" ||
		    oui == "F8:1E:DF") return "Apple";
		// Samsung
		if (oui == "00:15:99" || oui == "00:1A:8A" || oui == "00:21:19" ||
		    oui == "00:23:39" || oui == "00:26:37" || oui == "08:D4:2B" ||
		    oui == "10:D5:42" || oui == "14:49:E0" || oui == "24:4B:81" ||
		    oui == "30:96:FB" || oui == "34:23:BA" || oui == "4C:BC:A5" ||
		    oui == "50:01:BB" || oui == "5C:F6:DC" || oui == "78:52:1A" ||
		    oui == "84:11:9E" || oui == "90:18:7C" || oui == "94:35:0A" ||
		    oui == "A8:06:00" || oui == "BC:D1:1F" || oui == "C4:73:1E" ||
		    oui == "D0:22:BE" || oui == "E4:7C:F9" || oui == "F0:25:B7" ||
		    oui == "F4:7B:5E") return "Samsung";
		// Google
		if (oui == "00:1A:11" || oui == "3C:5A:B4" || oui == "54:60:09" ||
		    oui == "94:EB:2C" || oui == "F4:F5:D8" || oui == "F4:F5:E8") return "Google";
		// Intel
		if (oui == "00:1B:21" || oui == "00:1C:C0" || oui == "00:1E:64" ||
		    oui == "00:1F:3B" || oui == "00:22:FA" || oui == "3C:A9:F4" ||
		    oui == "4C:79:6E" || oui == "5C:87:9C" || oui == "68:05:CA" ||
		    oui == "84:3A:4B" || oui == "8C:EC:4B" || oui == "A4:4C:C8" ||
		    oui == "B4:6B:FC" || oui == "E8:B1:FC") return "Intel";
		// Amazon
		if (oui == "00:FC:8B" || oui == "0C:47:C9" || oui == "18:74:2E" ||
		    oui == "40:B4:CD" || oui == "44:65:0D" || oui == "68:37:E9" ||
		    oui == "74:C2:46" || oui == "84:D6:D0" || oui == "A0:02:DC" ||
		    oui == "AC:63:BE" || oui == "B4:7C:9C" || oui == "F0:F0:A4" ||
		    oui == "FC:65:DE") return "Amazon";
		// Raspberry Pi
		if (oui == "B8:27:EB" || oui == "DC:A6:32" || oui == "E4:5F:01") return "Raspberry Pi";
		// Dell
		if (oui == "00:14:22" || oui == "00:1A:A0" || oui == "00:1E:4F" ||
		    oui == "18:03:73" || oui == "24:B6:FD" || oui == "34:17:EB" ||
		    oui == "44:A8:42" || oui == "5C:26:0A" || oui == "74:86:7A" ||
		    oui == "98:90:96" || oui == "B0:83:FE" || oui == "D4:BE:D9" ||
		    oui == "F8:B1:56") return "Dell";
		// HP
		if (oui == "00:1B:78" || oui == "00:1E:0B" || oui == "00:21:5A" ||
		    oui == "00:25:B3" || oui == "10:1F:74" || oui == "2C:41:38" ||
		    oui == "3C:D9:2B" || oui == "68:B5:99" || oui == "80:C1:6E" ||
		    oui == "94:57:A5" || oui == "B4:B5:2F" || oui == "D8:D3:85") return "HP";
		// Lenovo
		if (oui == "00:1E:4C" || oui == "00:21:5E" || oui == "00:22:68" ||
		    oui == "28:D2:44" || oui == "40:1C:83" || oui == "50:7B:9D" ||
		    oui == "6C:C2:17" || oui == "70:72:0D" || oui == "98:FA:9B" ||
		    oui == "C8:5B:76" || oui == "E8:E0:B7" || oui == "F0:03:8C") return "Lenovo";

		return "";
	}

	std::string reverse_lookup(const std::string& ip, const std::string& mac){
		sockaddr_in sa{};
		sa.sin_family = AF_INET;
		inet_pton(AF_INET, ip.c_str(), &sa.sin_addr);

		char host[NI_MAXHOST];
		int result = getnameinfo((sockaddr*)&sa, sizeof(sa), host, sizeof(host),
		                         nullptr, 0, NI_NAMEREQD);
		if (result == 0){
			return std::string(host);
		}

		std::string vendor = mac_vendor_lookup(mac);
		if (!vendor.empty()){
			return vendor + " (" + ip + ")";
		}

		return ip;
	}

	void parse_arp_table(SharedState& shared){
		std::ifstream arp_file("/proc/net/arp");
		if (!arp_file.is_open()) return;

		std::string line;
		std::getline(arp_file, line); // skip header

		while (std::getline(arp_file, line)){
			std::istringstream iss(line);
			std::string ip, hw_type, flags, mac, mask, device;
			if (!(iss >> ip >> hw_type >> flags >> mac >> mask >> device))
				continue;
			// Skip incomplete entries
			if (flags == "0x0") continue;

			std::string key = "arp_" + ip;
			if (shared.devices.find(key) == shared.devices.end()){
				ServiceInfo info;
				info.ip = ip;
				info.target_host = reverse_lookup(ip, mac);
				info.port = RECV_PORT;
				info.source = DiscoverySource::ARP;
				shared.devices[key] = info;
			}
		}
	}

	std::string generate_boundary(){
		static const char chars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
		std::random_device rd;
		std::mt19937 gen(rd());
		std::uniform_int_distribution<> dis(0, sizeof(chars) - 2);
		std::string boundary = "----WifiTransferBoundary";
		for (int i = 0; i < 16; i++)
			boundary += chars[dis(gen)];
		return boundary;
	}

	std::string read_file(const std::string& path){
		std::ifstream file(path);
		if (!file.is_open()) return "";
		std::ostringstream ss;
		ss << file.rdbuf();
		return ss.str();
	}

	const std::string FRONTEND_DIR = "frontend/";

}

std::string save_to_dir(){
	const char* env = std::getenv("HOME");
	if (!env) env = std::getenv("USERPROFILE");
	if (!env) return "./";
	
	return std::string(env) + "/Downloads/wifi_transfer/";
}

std::string find_boundary(const std::string &buf){
	auto bpos = buf.find("boundary=");
	if (bpos != std::string::npos){
		bpos += 9; // skip "boundary="
		std::string boundary = "--";
		for (size_t i = bpos; i < buf.size() && buf[i] != '\r' && buf[i] != '\n'; ++i){
			boundary.push_back(buf[i]);
		}
		return boundary;
	}

	std::string wbkit = WEBKIT_BOUNDARY_STRING;
	auto idx = buf.find(wbkit);
	if (idx == std::string::npos) return "";
	std::string boundary;
	for (size_t i = 0; buf[idx + i] != '\r'; ++i){
		boundary.push_back(buf[idx + i]);
	}
	return boundary;
}

std::string upload_filename(std::string_view headers){
	constexpr std::string_view key = "filename=\"";
	auto start = headers.find(key);
	if (start == std::string_view::npos) return "unnamed.bin";
	start += key.size();
	auto end = headers.find_first_of("\"\r\n", start);
	if (end == std::string_view::npos || headers[end] != '"') return "unnamed.bin";

	auto name = headers.substr(start, end - start);
	auto slash = name.find_last_of("/\\");
	if (slash != std::string_view::npos) name.remove_prefix(slash + 1);
	if (name.empty() || name == "." || name == ".." || name.size() > 255)
		return "unnamed.bin";
	for (unsigned char c : name){
		if (c < 32 || c == 127) return "unnamed.bin";
	}
	return std::string(name);
}


TCPService::~TCPService(){
	stop();
}
std::string TCPService::build_dropdown(){
	std::lock_guard<std::mutex> lock(shared.mtx);
	parse_arp_table(shared);
	
	std::string html = "<select name=\"device\">";
	for (const auto& [name, info] : shared.devices){
		std::string label = info.target_host.empty() ? info.ip : info.target_host;
		if (info.source == DiscoverySource::ARP)
			label += " (ARP)";
		html += "<option value=\"" + name + "\">" + label + "</option>";
	}
	html += "</select>";
	return html;
}

std::string TCPService::write_post(){
	std::string dropdown = build_dropdown();
	std::string body = read_file(FRONTEND_DIR + "index.html");

	std::string placeholder = "{{DROPDOWN}}";
	auto pos = body.find(placeholder);
	if (pos != std::string::npos)
		body.replace(pos, placeholder.size(), dropdown);

	std::string response;
	response += HTTP_OK;
	response += "Content-Type: text/html\r\n";
	response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
	response += "\r\n";
	response += body;
	return response;
}

std::string TCPService::write_response(ParsingContext &ctx){
	std::string body = read_file(FRONTEND_DIR + "success.html");

	std::string placeholder = "{{FILE_COUNT}}";
	auto pos = body.find(placeholder);
	if (pos != std::string::npos)
		body.replace(pos, placeholder.size(), std::to_string(ctx.files.size()));

	std::string response;
	response += HTTP_OK;
	response += "Content-Type: text/html\r\n";
	response += "Content-Length: " + std::to_string(body.size()) + "\r\n";
	response += "\r\n";
	response += body;
	return response;
}



void TCPService::send_to_client(const std::string &r, int client_fd){
	send(client_fd, r.data(), r.size(), MSG_NOSIGNAL);
}

void TCPService::parse_header(ParsingContext &ctx){
	auto pos = ctx.bytes_stash.find(CTRL_CHARACTERS);
	ctx.files.push_back({upload_filename(std::string_view(ctx.bytes_stash).substr(0, pos)), {}});
	ctx.bytes_stash.erase(0, pos + 4);

	ctx.state = ParsingState::FILE_DATA;
}

void TCPService::parse_file_data(ParsingContext &ctx){
	auto pos = ctx.bytes_stash.find(ctx.wbkit_bound);
	auto& buf = ctx.files.back().data;
	if (pos != std::string::npos){
		if (ctx.bytes_stash.size() < pos + ctx.wbkit_bound.size() + 2) return;

		buf.insert(buf.end(), ctx.bytes_stash.data(), ctx.bytes_stash.data() + pos);
		ctx.bytes_stash.erase(0, pos + ctx.wbkit_bound.size());

		if (ctx.bytes_stash.substr(0, 2) == "--"){
			ctx.state = ParsingState::DONE;
		} else {
			ctx.state = ParsingState::MULTIPART_HEADER;
		}
	} else {
		std::size_t tail = ctx.wbkit_bound.size();
		if (ctx.bytes_stash.size() > tail){
			std::size_t write_size = ctx.bytes_stash.size() - tail;
			buf.insert(buf.end(), ctx.bytes_stash.data(), ctx.bytes_stash.data() + write_size);
			ctx.bytes_stash.erase(0, write_size);
		}
	}
}

void TCPService::forward_to_device(const std::string& device_name, ParsingContext &ctx){
	std::lock_guard<std::mutex> lock(shared.mtx);
	auto it = shared.devices.find(device_name);
	if (it == shared.devices.end()){
		std::cout << "[ERROR] Device not found: " << device_name << std::endl;
		shared.report("error", "Destination not found");
		return;
	}

	auto& info = it->second;
	int sock = socket(AF_INET, SOCK_STREAM, 0);
	if (sock < 0){
		std::cout << "[ERROR] Failed to create forwarding socket" << std::endl;
		shared.report("error", "Could not start forwarding");
		return;
	}

	sockaddr_in dest{};
	dest.sin_family = AF_INET;
	dest.sin_port = htons(info.port);
	inet_pton(AF_INET, info.ip.c_str(), &dest.sin_addr);

	if (connect(sock, (sockaddr*)&dest, sizeof(dest)) < 0){
		std::cout << "[ERROR] Failed to connect to " << info.ip << ":" << info.port << std::endl;
		shared.report("error", "Could not connect to " + info.ip);
		close(sock);
		return;
	}

	std::cout << "[OK] Connected to " << info.ip << ":" << info.port << std::endl;

	std::string boundary = generate_boundary();

	const std::string prefix = "--" + boundary +
		"\r\nContent-Disposition: form-data; name=\"file[]\"; filename=\"";
	constexpr std::string_view suffix = "\"\r\nContent-Type: application/octet-stream\r\n\r\n";
	const std::string final_bound = "--" + boundary + "--\r\n";
	size_t content_length = final_bound.size();
	for (const auto& file : ctx.files){
		content_length += prefix.size() + file.name.size() + suffix.size() + file.data.size() + 2;
	}

	// Send HTTP headers
	std::string request;
	request += "POST /upload HTTP/1.1\r\n";
	request += "Host: " + info.ip + ":" + std::to_string(info.port) + "\r\n";
	request += "Content-Type: multipart/form-data; boundary=" + boundary + "\r\n";
	request += "Content-Length: " + std::to_string(content_length) + "\r\n";
	request += "Connection: close\r\n";
	request += "\r\n";

	ssize_t n = send(sock, request.data(), request.size(), 0);
	if (n <= 0){
		std::cout << "[ERROR] Send failed during forwarding" << std::endl;
		shared.report("error", "Send failed to " + info.ip);
		close(sock);
		return;
	}

	for (const auto& file : ctx.files){
		std::string part_header = prefix + file.name;
		part_header += suffix;
		send(sock, part_header.data(), part_header.size(), 0);
		send(sock, file.data.data(), file.data.size(), 0);
		send(sock, "\r\n", 2, 0);
	}
	send(sock, final_bound.data(), final_bound.size(), 0);	

	// read response
	std::string response(1024, '\0');
	auto bytes = recv(sock, response.data(), response.size(), 0);
	if (bytes > 0 && (response.find("HTTP/1.1 200 ") == 0 || response.find("HTTP/1.0 200 ") == 0))
		shared.report("sent", "Delivered to " + info.ip);
	else
		shared.report("error", "Delivery not confirmed by " + info.ip);
	std::cout << "[OK] Receiver response: " << response.substr(0, response.find("\r\n")) << std::endl;

	close(sock);
	std::cout << "[OK] Forwarding complete (" << ctx.files.size() << " files via HTTP POST)"
		<< std::endl;
}

void TCPService::run_state_machine(int client_fd, std::string &buffer, ParsingContext &ctx){
	while (ctx.state != ParsingState::DONE){
		bool run = true;
		while (run){
			switch (ctx.state){
				case ParsingState::MULTIPART_HEADER:
					if (ctx.bytes_stash.find(CTRL_CHARACTERS) != std::string::npos){
						parse_header(ctx);
					} else {
						run = false;
					}
					break;

				case ParsingState::FILE_DATA:
					parse_file_data(ctx);
					if (ctx.state == ParsingState::FILE_DATA){
						run = false;
					}
					break;

				case ParsingState::DONE:
					run = false;
					break;
			}
		}
		if (ctx.state == ParsingState::DONE) return;
		int bytes_amt = recv(client_fd, buffer.data(), buffer.size(), 0);
		if (bytes_amt <= 0) return;
		ctx.bytes_stash.append(buffer, 0, bytes_amt);
	}
}

void TCPService::serve_receiver_script(int client_fd){
	std::string script = read_file("py/receiver.py");
	std::string response;
	response += HTTP_OK;
	response += "Content-Type: text/x-python\r\n";
	response += "Content-Disposition: attachment; filename=\"receiver.py\"\r\n";
	response += "Content-Length: " + std::to_string(script.size()) + "\r\n";
	response += "\r\n";
	response += script;
	send_to_client(response, client_fd);
}

void TCPService::start(){
	socket_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (socket_fd < 0){
		std::cout << "[ERROR] Socket creation failed" << std::endl;
		shared.report("failed", std::strerror(errno));
		return;
	}
	std::cout << "[OK] Socket created" << std::endl;

	int reuse = 1;
	setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

	auto tcp_addr = make_server();
	if (bind(socket_fd, (struct sockaddr*)&tcp_addr, sizeof(tcp_addr)) < 0 || listen(socket_fd, 5) < 0){
		auto error = "Port " + std::to_string(TCP_PORT) + ": " + std::strerror(errno);
		shared.report("failed", error);
		std::cerr << "[ERROR] " << error << std::endl;
		return;
	}
	std::cout << "[OK] Listening on port " << TCP_PORT << std::endl;
	if (shared.dashboard) shared.report("ready", transfer_url());

	running = true;
	auto report = [this](std::string_view action, const BrowserSessions::Client& client){
		report_presence(shared, action, client);
	};
	using Clock = BrowserSessions::Clock;
	auto sweep = Clock::now();
	pollfd listener{socket_fd, POLLIN, 0};
	while (running){
		auto now = Clock::now();
		if (now >= sweep){
			sessions.expire(report, now);
			sweep = now + std::chrono::seconds(1);
		}
		auto wait = std::chrono::ceil<std::chrono::milliseconds>(sweep - now);
		int ready = poll(&listener, 1, static_cast<int>(wait.count()));
		if (ready < 0 && errno != EINTR) break;
		if (ready <= 0) continue;
		if (!(listener.revents & POLLIN)) break;

	sockaddr_in peer{};
	socklen_t peer_size = sizeof(peer);
	int client_fd = accept(socket_fd, reinterpret_cast<sockaddr*>(&peer), &peer_size);
	if (client_fd < 0) continue;

	std::thread([this, client_fd, peer, report](){
		std::string buffer(8192, '\0');
		std::string request;
		size_t header_end;
		while ((header_end = request.find(CTRL_CHARACTERS)) == std::string::npos){
			if (request.size() >= 32768){
				send_to_client("HTTP/1.1 431 Request Header Fields Too Large\r\nConnection: close\r\n\r\n", client_fd);
				close(client_fd);
				return;
			}
			auto bytes = recv(client_fd, buffer.data(), buffer.size(), 0);
			if (bytes <= 0){
				close(client_fd);
				return;
			}
			request.append(buffer.data(), bytes);
		}
		char ip[INET_ADDRSTRLEN]{};
		inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));

		if (request.rfind("POST /heartbeat ", 0) == 0){
			std::string_view headers(request.data(), header_end);
			auto id = header_value(headers, "X-Wifi-Session");
			if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != id.npos){
				send_to_client("HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", client_fd);
			} else if (!sessions.heartbeat(id, ip, header_value(headers, "User-Agent"), report)){
				send_to_client("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", client_fd);
			} else {
				send_to_client("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n", client_fd);
			}
		} else if (request.rfind("GET /receiver ", 0) == 0){
			std::cout << "[OK] Serving receiver.py download" << std::endl;
			shared.report("visit", std::string(ip) + " requested receiver.py");
			serve_receiver_script(client_fd);
		} else if (request.rfind("GET /styles.css ", 0) == 0 || request.rfind("GET /presence.js ", 0) == 0){
			bool script = request.rfind("GET /presence.js ", 0) == 0;
			auto body = read_file(FRONTEND_DIR + (script ? "presence.js" : "styles.css"));
			std::string response = HTTP_OK;
			response += script ? "Content-Type: text/javascript\r\n" : "Content-Type: text/css\r\n";
			response += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
			response += body;
			send_to_client(response, client_fd);
		} else if (request.rfind("GET ", 0) == 0){
			std::cout << "[OK] Serving form page" << std::endl;
			if (request.find("GET / ") == 0)
				shared.report("visit", std::string(ip) + " opened the transfer page");
			send_to_client(write_post(), client_fd);
		} else if (request.rfind("POST /upload ", 0) == 0){
			ParsingContext ctx{};
			std::string selected_device;
			std::cout << "[OK] Handling file upload" << std::endl;
			shared.report("upload", std::string(ip) + " started an upload");

			// Tell Chrome to send the body now
			if (request.find("Expect: 100-continue") != std::string::npos ||
			    request.find("Expect: 100-Continue") != std::string::npos){
				std::string cont = "HTTP/1.1 100 Continue\r\n\r\n";
				send(client_fd, cont.data(), cont.size(), 0);
			}

			ctx.bytes_stash.append(request);
			ctx.wbkit_bound = find_boundary(ctx.bytes_stash);

			// The form sends the destination first. Keep the following file headers intact.
			ctx.wbkit_bound.insert(0, "\r\n");
			while (true){
				auto key = ctx.bytes_stash.find("name=\"device\"");
				auto start = ctx.bytes_stash.find(CTRL_CHARACTERS, key);
				if (start != std::string::npos){
					start += 4;
					auto end = ctx.bytes_stash.find(ctx.wbkit_bound, start);
					if (end != std::string::npos){
						selected_device = ctx.bytes_stash.substr(start, end - start);
						ctx.bytes_stash.erase(0, end + ctx.wbkit_bound.size());
						break;
					}
				}
				int more = recv(client_fd, buffer.data(), buffer.size(), 0);
				if (more <= 0){
					close(client_fd);
					return;
				}
				ctx.bytes_stash.append(buffer, 0, more);
			}

			run_state_machine(client_fd, buffer, ctx);

			if (ctx.state == ParsingState::DONE){
				send_to_client(write_response(ctx), client_fd);
				std::cout << "[OK] Upload complete - " << ctx.files.size() << " files" << std::endl;
				shared.report("upload", "Upload complete: " + std::to_string(ctx.files.size()) +
					(ctx.files.size() == 1 ? " file" : " files"));

				if (!selected_device.empty()){
					forward_to_device(selected_device, ctx);
				}
			}
		}

		close(client_fd);
	}).detach();
	} 
}
void TCPService::stop(){
	running = false;
	if (socket_fd >= 0) close(socket_fd);
}

int main(int argc, char** argv){
	if (argc == 1){
		auto binary = std::filesystem::read_symlink("/proc/self/exe");
		auto script = binary.parent_path().parent_path() / "py/dashboard.py";
		constexpr auto python = "/usr/bin/python3";
		execl(python, python, script.c_str(), binary.c_str(), save_to_dir().c_str(), nullptr);
		std::perror("Cannot start dashboard with /usr/bin/python3");
		return 1;
	}

	SharedState shared;
	const std::string_view mode = argc == 2 ? argv[1] : "";
	if (mode == "--dashboard-child"){
		// Do not leave listeners behind if the desktop process is killed.
		if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() == 1) return 1;
		shared.dashboard = true;
	} else if (mode == "--headless" || mode == "--hl"){
		print_transfer_url();
	} else {
		std::cerr << "Usage: " << argv[0] << " [--headless | --hl]\n";
		return 1;
	}
	TCPService tcp(shared);
	MDNSService mdns(shared);
	ReceiverService receiver(shared);

	std::thread mdns_thread(&MDNSService::start, &mdns);
	std::thread recv_thread(&ReceiverService::start, &receiver);
	tcp.start();

	mdns_thread.join();
	recv_thread.join();

	return 0;
}
