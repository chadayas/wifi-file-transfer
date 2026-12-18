#include "inc/receiver.hpp"
#include "inc/server.hpp"
#include <cerrno>
#include <fstream>

namespace {
	bool save_upload(const std::string& dir, const std::string& name, std::string_view data, const SharedState& shared){
		const std::filesystem::path path(name);
		std::string target = dir + name;
		for (size_t n = 1; ; ++n){
			// Exclusive creation also prevents following an existing symlink.
			std::ofstream out(target, std::ios::binary | std::ios::noreplace);
			if (out){
				out.write(data.data(), static_cast<std::streamsize>(data.size()));
				out.close();
				if (!out){
					std::error_code error;
					std::filesystem::remove(target, error);
					return false;
				}
				std::cout << "[RECV OK] Saved " << target << " (" << data.size() << " bytes)" << std::endl;
				shared.report("saved", "Saved " + target.substr(dir.size()));
				return true;
			}
			if (errno != EEXIST) return false;
			target = dir + path.stem().string() + " (" + std::to_string(n) + ")" + path.extension().string();
		}
	}
}

ReceiverService::~ReceiverService(){
	stop();
}


bool ReceiverService::recv_exact(int fd, void* buf, size_t len){
	size_t total = 0;
	while (total < len){
		ssize_t n = recv(fd, (char*)buf + total, len - total, 0);
		if (n <= 0) return false;
		total += n;
	}
	return true;
}

std::string ReceiverService::recv_all(int fd){
	std::string data;
	char buf[8192];

	// First, read until we have the full headers
	while (true){
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		if (n <= 0) break;
		data.append(buf, n);
		if (data.find("\r\n\r\n") != std::string::npos) break;
	}

	// Parse Content-Length from headers
	size_t cl_pos = data.find("Content-Length: ");
	if (cl_pos == std::string::npos) return data;

	size_t cl_end = data.find("\r\n", cl_pos);
	size_t content_length = std::stoul(data.substr(cl_pos + 16, cl_end - cl_pos - 16));

	size_t header_end = data.find("\r\n\r\n") + 4;
	size_t body_so_far = data.size() - header_end;

	// Read remaining body
	while (body_so_far < content_length){
		ssize_t n = recv(fd, buf, sizeof(buf), 0);
		if (n <= 0) break;
		data.append(buf, n);
		body_so_far += n;
	}

	return data;
}

void ReceiverService::handle_client(int peer_fd){
	std::string data = recv_all(peer_fd);
	if (data.empty()){
		close(peer_fd);
		return;
	}

	// Check it's a POST to /upload
	if (data.find("POST /upload") == std::string::npos){
		std::string resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
		send(peer_fd, resp.data(), resp.size(), 0);
		close(peer_fd);
		return;
	}

	// Find the boundary from Content-Type header
	std::string boundary = find_boundary(data);
	if (boundary.empty()){
		// Try standard boundary format: boundary=XXXX
		size_t bpos = data.find("boundary=");
		if (bpos != std::string::npos){
			size_t bstart = bpos + 9;
			size_t bend = data.find("\r\n", bstart);
			boundary = "--" + data.substr(bstart, bend - bstart);
		}
	}

	if (boundary.empty()){
		std::cout << "[RECV ERROR] No boundary found" << std::endl;
		std::string resp = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
		send(peer_fd, resp.data(), resp.size(), 0);
		close(peer_fd);
		return;
	}

	std::cout << "[RECV OK] Boundary: " << boundary << std::endl;

	// Find body start (after \r\n\r\n)
	size_t body_start = data.find("\r\n\r\n");
	if (body_start == std::string::npos){
		close(peer_fd);
		return;
	}
	body_start += 4;

	std::string_view body(data);
	body.remove_prefix(body_start);
	const std::string delimiter = "\r\n" + boundary;
	std::string dir = save_to_dir();
	std::error_code error;
	std::filesystem::create_directories(dir, error);

	int file_count = 0;
	size_t pos = 0;

	while (true){
		// Find next boundary
		size_t part_start = body.find(boundary, pos);
		if (part_start == std::string::npos) break;
		part_start += boundary.size();

		// Check for final boundary --
		if (body.substr(part_start, 2) == "--") break;

		// Skip past \r\n after boundary
		part_start += 2;

		// Find the end of part headers
		size_t header_end = body.find("\r\n\r\n", part_start);
		if (header_end == std::string::npos) break;

		auto name = upload_filename(body.substr(part_start, header_end - part_start));
		header_end += 4;
		size_t data_end = body.find(delimiter, header_end);
		if (data_end == std::string_view::npos) break;
		if (error || !save_upload(dir, name, body.substr(header_end, data_end - header_end), shared)){
			shared.report("error", "Could not save " + name);
			const std::string error = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 0\r\n\r\n";
			send(peer_fd, error.data(), error.size(), 0);
			close(peer_fd);
			return;
		}
		file_count++;
		pos = data_end + 2;
	}

	std::cout << "[RECV OK] Received " << file_count << " files via HTTP POST" << std::endl;

	std::string resp_body = "{\"status\":\"ok\",\"files\":" + std::to_string(file_count) + "}";
	std::string resp = "HTTP/1.1 200 OK\r\n";
	resp += "Content-Type: application/json\r\n";
	resp += "Content-Length: " + std::to_string(resp_body.size()) + "\r\n";
	resp += "\r\n";
	resp += resp_body;
	send(peer_fd, resp.data(), resp.size(), 0);

	close(peer_fd);
}

void ReceiverService::start(){
	socket_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (socket_fd < 0){
		std::cout << "[RECV ERROR] Socket creation failed" << std::endl;
		shared.report("error", "Receiver socket unavailable");
		return;
	}

	int reuse = 1;
	setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(RECV_PORT);
	addr.sin_addr.s_addr = INADDR_ANY;

	if (bind(socket_fd, (sockaddr*)&addr, sizeof(addr)) < 0 || listen(socket_fd, 5) < 0){
		shared.report("error", "Receiver unavailable on port " + std::to_string(RECV_PORT));
		std::cout << "[RECV ERROR] Bind or listen failed" << std::endl;
		return;
	}

	std::cout << "[RECV OK] HTTP receiver listening on port " << RECV_PORT << std::endl;
	shared.report("receiver", "Receiver listening on port " + std::to_string(RECV_PORT));

	running = true;
	while (running){
		int peer_fd = accept(socket_fd, nullptr, nullptr);
		if (peer_fd < 0) continue;

		std::cout << "[RECV OK] Peer connected" << std::endl;
		handle_client(peer_fd);
	}
}

void ReceiverService::stop(){
	running = false;
	if (socket_fd >= 0) close(socket_fd);
}
