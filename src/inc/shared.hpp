#ifndef GUARD_SHARED_H
#define GUARD_SHARED_H

#include<mutex>
#include<map>
#include<string>
#include<unistd.h>
#include<string_view>

#define RECV_PORT 9090

enum class DiscoverySource { MDNS, ARP };

struct ServiceInfo {
	std::string ip;
	std::string target_host;
	uint16_t port = RECV_PORT;
	DiscoverySource source = DiscoverySource::MDNS;
};

struct SharedState {
	std::mutex mtx;
	std::map<std::string,ServiceInfo> devices;
	bool dashboard = false;

	// The dashboard owns fd 3 in its child. Keep each event within one pipe write.
	void report(std::string_view kind, std::string_view message) const {
		if (!dashboard) return;
		std::string line(kind);
		line += '\t';
		for (unsigned char c : message.substr(0, 2048)){
			line += c < 32 ? ' ' : c;
		}
		line += '\n';
		write(3, line.data(), line.size());
	}
};

#endif
