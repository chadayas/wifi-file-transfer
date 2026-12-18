#ifndef GUARD_SERVER_H
#define GUARD_SERVER_H

#include "shared.hpp"
#include "presence.hpp"
#include<iostream>
#include<sys/socket.h>
#include<netinet/in.h>
#include<unistd.h>
#include<fstream>
#include<cctype>
#include<iomanip>
#include<iterator>
#include<sstream>
#include<vector>
#include<string>
#include<string_view>
#include<thread>
#include<mutex>
#include<cstdlib>
#include<arpa/inet.h>

#define TCP_PORT 8080
#define CONTENT_LENGTH_STRING "Content-Length: "
#define WEBKIT_BOUNDARY_STRING "------WebKitFormBoundary"
#define HTTP_OK "HTTP/1.1 200 OK\r\n"
#define CTRL_CHARACTERS "\r\n\r\n"

enum class ParsingState {
	MULTIPART_HEADER,
	FILE_DATA,
	DONE
};

struct UploadFile {
	std::string name;
	std::vector<char> data;
};

struct ParsingContext {
	ParsingState state = ParsingState::MULTIPART_HEADER;
	std::string bytes_stash;
	std::string wbkit_bound;
	std::vector<UploadFile> files;
};



std::string find_boundary(const std::string &buffer);
std::string upload_filename(std::string_view headers);
std::string save_to_dir();

class TCPService {
public:
	TCPService(SharedState &s) : shared(s), running(false),
	socket_fd(-1) {}
	
	~TCPService();

	void start();
	void stop();

private:
	void send_to_client(const std::string &response, int client_fd);
	std::string write_post();
	std::string write_response(ParsingContext &ctx);
	std::string build_dropdown();

	void run_state_machine(int client_fd, std::string &buffer, ParsingContext &ctx);
	void parse_header(ParsingContext &ctx);
	void parse_file_data(ParsingContext &ctx);
	void forward_to_device(const std::string& device_name, ParsingContext &ctx);
	void serve_receiver_script(int client_fd);

private:
	bool running;
	int socket_fd;
	SharedState& shared;
	BrowserSessions sessions;
};



#endif
