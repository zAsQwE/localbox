// LocalBox for Switch — rooms, entities and the Ecast protocol (port of android/server: room.go,
// ecast.go, audience.go, stack.go). All engine state is guarded by Engine::mu, like the single
// JavaScript thread of the desktop server.
#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "third_party/json.hpp"

namespace lbx {

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

struct Rule {
    bool read = false, write = false;
    std::string to;   // "all" | role name | "id"
    std::string id;   // profile id when to == "id"
};

struct Client {
    int id = 0;
    std::string roomCode;
    int profileId = 0;   // 0 = no profile (audience)
    std::string role, userId, server = "ecast";
    bool isHost = false, isPlayer = false;
    std::string origin;   // http(s)://host of this connection, for links
    std::function<void(const std::string&)> send;   // queue a text frame
    std::function<void()> close;                    // end the connection
};
using ClientPtr = std::shared_ptr<Client>;

struct Entity {
    std::string type;
    std::vector<Rule> acl;
    int version = 1;
    json from = nullptr;
    json val = nullptr;
    json restrictions = nullptr;
    json extra = json::object();
    bool locked = false;
};

struct Player {
    int profileId = 0;
    std::string userId, name, role;
    ClientPtr client;
    bool connected = false, banned = false, everConnected = false;
};

struct Room {
    std::string serverUrl, appTag, appId, code, token;
    bool locked = false, gameStarted = false, audienceEnabled = false, blobcast = false;
    std::string password, moderatorPassword, hostUserId;
    int maxPlayers = 8, minPlayers = 1, pc = 0, nextProfileId = 1, audienceCount = 0;
    Clock::time_point createdAt = Clock::now();
    std::map<std::string, Entity> entities;
    std::unique_ptr<Player> host;
    std::map<int, Player> players;
    std::vector<std::string> banned;
    std::map<int, ClientPtr> audienceClients;
    std::map<std::string, Clock::time_point> audiencePush;   // key -> when to send
};

struct Games {
    std::map<std::string, std::string> appTags;   // appTag -> appId
    std::map<std::string, std::string> appIds;    // appId -> appTag
    std::map<std::string, int> maxPlayers, minPlayers;
};

using Logger = std::function<void(const std::string&)>;

class Engine {
public:
    std::mutex mu;
    Logger log = [](const std::string&) {};
    std::string serverUrl = "localhost";
    std::string storageDir = "storage";
    Games games;

    void loadGames(const std::string& text);
    // HTTP side (caller holds mu).
    json createRoom(json params, const std::string& host);
    json roomInfo(const std::string& code, const std::string& host);
    // WebSocket side (caller holds mu).
    bool ecastConnect(const ClientPtr& client, const std::string& code, const std::map<std::string, std::string>& query);
    void ecastMessage(const ClientPtr& client, const std::string& text);
    void disconnect(const ClientPtr& client);
    // Coalesced audience notifications; call every ~50 ms (takes mu itself).
    void tick();
    json status();
    void closeAll();
    int nextClientId() { return ++clientSeq_; }

private:
    Room* room(const std::string& code);
    std::string registerGame(json& params);
    void sendEcast(const ClientPtr& client, Room* room, json msg, const json& re);
    void sendOk(const ClientPtr& client, Room* room, const json& re);
    void sendError(const ClientPtr& client, Room* room, const json& re, int code, const std::string& extra = "");
    ClientPtr clientOf(Room& room, int profileId);
    std::string userIdOf(Room& room, int profileId);
    Player* findByUserId(Room& room, const std::string& userId);
    bool nameTaken(Room& room, const std::string& name);
    int playerCount(Room& room);
    bool isFull(Room& room) { return playerCount(room) >= room.maxPlayers; }
    void sendTo(Room& room, int profileId, const json& msg, const json& re = nullptr);
    void sendToHost(Room& room, const json& msg);
    void sendToAudience(Room& room, const json& msg);
    void sendToAll(Room& room, const json& msg);
    void sendByAcl(Room& room, const std::vector<Rule>& acl, const json& msg, bool toHost);
    json getBody(Room& room, const std::string& key);
    void notify(Room& room, const std::string& key, bool notifyHost, int exceptProfileId);
    void createEntity(Room& room, const std::string& type, const std::string& key, const json& acl, const json& content);
    void setEntity(Room& room, const std::string& type, const std::string& key, const json& acl, const json& content);
    void applyContent(Entity& entity, const json& content);
    bool adjustNumber(Room& room, const std::string& key, const json& times, int from, double sign);
    void connect(Room& room, const ClientPtr& client, const std::string& userId, std::string name, const std::string& role);
    void closeRoom(Room& room, const std::string& why);
    void dispatch(const ClientPtr& client, const json& msg);
    int handleEntity(const ClientPtr& client, Room& room, const json& msg, const std::string& type, const std::string& action);
    void dispatchAudience(const ClientPtr& client, Room& room, const json& msg);
    void dispatchStack(const ClientPtr& client, Room& room, const json& msg);
    std::string createArtifact(const std::string& category, const json& blob);

    std::map<std::string, std::unique_ptr<Room>> rooms_;
    int clientSeq_ = 1000000;
    int artifactSeq_ = 1;
};

std::vector<Rule> parseAcl(const json& list);
bool aclVisible(const std::vector<Rule>& acl, const std::string& role, int profileId);
bool aclReadable(const std::vector<Rule>& acl, const std::string& role, int profileId);
bool aclLockedFor(const std::vector<Rule>& acl, const std::string& role, int profileId);
std::string makeToken(int length = 24);
std::string makeCode();

}  // namespace lbx
