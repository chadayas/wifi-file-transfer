#include "../src/inc/presence.hpp"
#include <cassert>
#include <vector>

int main(){
	using namespace std::chrono_literals;
	BrowserSessions sessions;
	auto start = BrowserSessions::Clock::now();
	std::vector<std::string> changes;
	auto record = [&](std::string_view action, const BrowserSessions::Client& client){
		changes.push_back(std::string(action) + " " + std::to_string(client.number));
		assert(client.active == (action != "inactive" && action != "removed"));
		if (client.number == 1) assert(client.label == "iPhone · Safari");
	};
	const char* agent = "iPhone AppleWebKit/605 Mobile Safari/604";
	sessions.heartbeat("one", "192.168.1.2", agent, record, start);
	sessions.heartbeat("two", "192.168.1.2", agent, record, start);
	sessions.heartbeat("two", "192.168.1.2", agent, record, start + 10s);
	sessions.expire(record, start + 14999ms);
	assert((changes == std::vector<std::string>{"joined 1", "joined 2", "seen 2"}));
	changes.clear();
	sessions.expire(record, start + 15s);
	sessions.expire(record, start + 16s);
	sessions.heartbeat("one", "192.168.1.3", agent, record, start + 17s);
	assert((changes == std::vector<std::string>{"inactive 1", "returned 1"}));
	changes.clear();
	sessions.expire(record, start + 31min);
	sessions.heartbeat("one", "192.168.1.2", agent, record, start + 32min);
	assert((changes == std::vector<std::string>{"inactive 1", "removed 1", "inactive 2", "removed 2", "joined 3"}));
}
