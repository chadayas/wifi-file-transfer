#pragma once

#include <chrono>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

// Presence is independent of mDNS/ARP destinations. A session ID is not authorization.
class BrowserSessions {
public:
	using Clock = std::chrono::steady_clock;
	struct Client {
		unsigned number;
		std::string ip, label;
		std::time_t joined, last_seen;
		Clock::time_point last_beat;
		bool active;
	};

	// Emit under the same lock as the update so a concurrent expiry cannot
	// overtake a returning client's heartbeat on the dashboard pipe.
	template<class Emit>
	bool heartbeat(std::string_view id, const char* ip, std::string_view agent, Emit emit,
	               Clock::time_point now = Clock::now()){
		std::lock_guard<std::mutex> lock(mutex);
		auto it = clients.find(id);
		auto wall = std::time(nullptr);
		if (it == clients.end()){
			if (clients.size() >= 256) return false;
			Client client{++sequence, ip, describe(agent), wall, wall, now, true};
			auto added = clients.emplace(id, std::move(client));
			emit("joined", added.first->second);
		} else {
			auto& client = it->second;
			client.ip = ip;
			client.last_seen = wall;
			client.last_beat = now;
			bool returning = !client.active;
			client.active = true;
			emit(returning ? "returned" : "seen", client);
		}
		return true;
	}

	template<class Emit>
	void expire(Emit emit, Clock::time_point now = Clock::now()){
		std::lock_guard<std::mutex> lock(mutex);
		for (auto it = clients.begin(); it != clients.end(); ){
			auto& client = it->second;
			auto age = now - client.last_beat;
			if (client.active && age >= std::chrono::seconds(15)){
				client.active = false;
				emit("inactive", client);
			}
			if (age >= std::chrono::minutes(30)){
				emit("removed", client);
				it = clients.erase(it);
			} else ++it;
		}
	}

private:
	static std::string describe(std::string_view agent){
		auto has = [agent](std::string_view token){ return agent.find(token) != agent.npos; };
		std::string device = has("iPhone") ? "iPhone" : has("iPad") ? "iPad" :
			has("Android") ? "Android" : has("Windows") ? "Windows" :
			has("Macintosh") ? "Mac" : has("Linux") ? "Linux" : "Unknown device";
		const char* browser = has("Edg/") || has("EdgiOS") || has("EdgA/") ? "Edge" :
			has("Firefox/") || has("FxiOS/") ? "Firefox" :
			has("Chrome/") || has("CriOS/") ? "Chrome" : has("Safari/") ? "Safari" : "Browser";
		return device + " · " + browser;
	}

	std::mutex mutex;
	std::map<std::string, Client, std::less<>> clients;
	unsigned sequence = 0;
};
