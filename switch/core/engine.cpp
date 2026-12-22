#include "engine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <sys/stat.h>

namespace lbx {

namespace {

std::mt19937& rng() {
    static thread_local std::mt19937 generator{std::random_device{}()};
    return generator;
}

const std::map<int, std::string> kErrors = {
    {1000, "internal error"}, {1002, "unable to connect to room"}, {2001, "parse error in ecast protocol"},
    {2002, "missing opcode"}, {2003, "invalid opcode"}, {2004, "invalid arguments"}, {2005, "entity not found"},
    {2006, "an entity already exists with that key"}, {2009, "room is locked"}, {2010, "room is full"},
    {2013, "room not found"}, {2014, "requested role does not exist"}, {2019, "missing name"},
    {2023, "permission denied"}, {2024, "not connected to a room"}, {2028, "the entity is locked"},
};

std::string dump(const json& value) { return value.dump(-1, ' ', false, json::error_handler_t::replace); }

std::string str(const json& object, const char* name) {
    if (!object.is_object()) return "";
    auto it = object.find(name);
    return it != object.end() && it->is_string() ? it->get<std::string>() : "";
}
bool has(const json& object, const char* name) { return object.is_object() && object.contains(name) && !object[name].is_null(); }
bool finiteNumber(const json& value) { return value.is_number() && std::isfinite(value.get<double>()); }
double number(const json& value, double fallback) { return value.is_number() ? value.get<double>() : fallback; }
bool truthy(const json& value) { return value.is_boolean() ? value.get<bool>() : false; }
json orDefault(const json& object, const char* name, json fallback) { return has(object, name) ? object[name] : fallback; }
// A JSON number from a JS client: integers stay integers.
json numberValue(double value) {
    if (std::trunc(value) == value && std::fabs(value) < 9007199254740992.0) return json(static_cast<long long>(value));
    return json(value);
}
bool safeInteger(const json& value, double& out) {
    if (!finiteNumber(value)) return false;
    out = value.get<double>();
    return std::trunc(out) == out && std::fabs(out) <= 9007199254740991.0;
}
bool safeId(const std::string& value, size_t max = 128) {
    if (value.empty() || value.size() > max) return false;
    for (unsigned char c : value) if (c < 0x20 || c == 0x7f) return false;
    return true;
}
bool validAcl(const json& value) {
    if (value.is_null()) return true;
    if (!value.is_array()) return false;
    for (auto& item : value) if (!item.is_string()) return false;
    return true;
}
json noOk = json::array({"object/get", "text/get", "number/get", "doodle/get", "room/get-audience", "room/exit", "echo"});
bool isNoOk(const std::string& op) { return std::find(noOk.begin(), noOk.end(), op) != noOk.end(); }

json buildContent(const std::string& type, const std::string& action, const json& p) {
    if (type == "object") return {{"val", orDefault(p, "val", json::object())}};
    if (type == "text") {
        json c = {{"val", orDefault(p, "val", "")}};
        if (action == "create" && has(p, "accept")) c["accept"] = p["accept"];
        return c;
    }
    if (type == "number") {
        if (action == "create" || action == "set") {
            json restrictions = {{"increment", orDefault(p, "increment", 0)}, {"type", orDefault(p, "type", "int")}};
            if (has(p, "max")) restrictions["max"] = p["max"];
            if (has(p, "min")) restrictions["min"] = p["min"];
            return {{"val", orDefault(p, "val", 0)}, {"restrictions", restrictions}};
        }
        return {{"val", p.value("val", json(nullptr))}};
    }
    if (type == "doodle" && action == "create") {
        return {{"val", {{"colors", p.value("colors", json(nullptr))}, {"lines", json::array()}, {"live", truthy(p.value("live", json(false)))},
                         {"maxLayer", orDefault(p, "maxLayer", 0)}, {"maxPoints", orDefault(p, "maxPoints", 0)},
                         {"size", orDefault(p, "size", json{{"width", 0}, {"height", 0}})}, {"weights", p.value("weights", json(nullptr))}}}};
    }
    return {{"val", p.value("val", json(nullptr))}};
}

bool ruleHits(const Rule& rule, const std::string& role, int profileId) {
    return rule.to == "all" || rule.to == role || (rule.to == "id" && rule.id == std::to_string(profileId));
}

}  // namespace

std::string makeToken(int length) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    std::uniform_int_distribution<int> pick(0, 15);
    for (int i = 0; i < length; i++) out += hex[pick(rng())];
    return out;
}

std::string makeCode() {
    std::string out;
    std::uniform_int_distribution<int> pick(0, 25);
    for (int i = 0; i < 4; i++) out += char('A' + pick(rng()));
    return out;
}

std::vector<Rule> parseAcl(const json& list) {
    std::vector<Rule> rules;
    if (!list.is_array()) return rules;
    for (auto& item : list) {
        if (!item.is_string()) continue;
        std::string text = item.get<std::string>();
        size_t space = text.find(' ');
        if (space == std::string::npos) continue;
        std::string flags = text.substr(0, space), target = text.substr(space + 1);
        Rule rule;
        rule.read = flags.find('r') != std::string::npos;
        rule.write = flags.find('w') != std::string::npos;
        if (target == "*") rule.to = "all";
        else if (target.rfind("role:", 0) == 0) rule.to = target.substr(5);
        else if (target.rfind("id:", 0) == 0) { rule.to = "id"; rule.id = target.substr(3); }
        else continue;
        rules.push_back(rule);
    }
    return rules;
}

bool aclVisible(const std::vector<Rule>& acl, const std::string& role, int profileId) {
    for (auto& rule : acl) if (ruleHits(rule, role, profileId)) return true;
    return false;
}
bool aclReadable(const std::vector<Rule>& acl, const std::string& role, int profileId) {
    for (auto& rule : acl) if (ruleHits(rule, role, profileId) && rule.read) return true;
    return false;
}
bool aclLockedFor(const std::vector<Rule>& acl, const std::string& role, int profileId) {
    for (auto& rule : acl) if (ruleHits(rule, role, profileId) && rule.write) return false;
    return true;
}

// ---------------- games ----------------

void Engine::loadGames(const std::string& text) {
    json data = json::parse(text, nullptr, false);
    if (!data.is_object()) return;
    // Each section is copied first: iterating items() of a temporary would dangle.
    const json tags = data.value("appTags", json::object()), ids = data.value("appIds", json::object());
    const json most = data.value("maxPlayers", json::object()), least = data.value("minPlayers", json::object());
    for (auto& [k, v] : tags.items()) if (v.is_string()) games.appTags[k] = v.get<std::string>();
    for (auto& [k, v] : ids.items()) if (v.is_string()) games.appIds[k] = v.get<std::string>();
    for (auto& [k, v] : most.items()) if (v.is_number()) games.maxPlayers[k] = v.get<int>();
    for (auto& [k, v] : least.items()) if (v.is_number()) games.minPlayers[k] = v.get<int>();
}

std::string Engine::registerGame(json& p) {
    std::string appId = str(p, "appId"), appTag = str(p, "appTag");
    if (appTag.empty() && !appId.empty() && games.appIds.count(appId)) appTag = games.appIds[appId];
    if (appTag.empty()) appTag = appId;
    if (!appTag.empty() && !appId.empty()) { games.appTags[appTag] = appId; games.appIds[appId] = appTag; }
    return appTag;
}

// ---------------- rooms over HTTP ----------------

Room* Engine::room(const std::string& code) {
    auto it = rooms_.find(code);
    return it == rooms_.end() ? nullptr : it->second.get();
}

json Engine::createRoom(json p, const std::string& host) {
    if (!p.is_object() || !safeId(str(p, "userId"))) return {{"status", 400}, {"ok", false}, {"error", "missing required field userId"}};
    if (str(p, "appTag").empty() && str(p, "appId").empty()) return {{"status", 400}, {"ok", false}, {"error", "missing required field appTag"}};
    if (!safeId(str(p, "appTag").empty() ? "x" : str(p, "appTag"), 64) || !safeId(str(p, "appId").empty() ? "x" : str(p, "appId"), 64))
        return {{"status", 400}, {"ok", false}, {"error", "invalid room parameters"}};
    std::string appTag = registerGame(p);
    auto r = std::make_unique<Room>();
    r->serverUrl = serverUrl;
    r->appTag = appTag;
    r->appId = games.appTags.count(appTag) ? games.appTags[appTag] : (str(p, "appId").empty() ? appTag : str(p, "appId"));
    do r->code = makeCode(); while (rooms_.count(r->code));
    r->token = makeToken(24);
    r->audienceEnabled = truthy(p.value("audienceEnabled", json(false)));
    r->password = str(p, "password").substr(0, 128);
    r->moderatorPassword = str(p, "moderatorPassword").substr(0, 128);
    r->hostUserId = str(p, "userId");
    int gMax = games.maxPlayers.count(appTag) ? games.maxPlayers[appTag] : 0;
    int gMin = games.minPlayers.count(appTag) ? games.minPlayers[appTag] : 0;
    double wantMax = number(p.value("maxPlayers", json(nullptr)), 0), wantMin = number(p.value("minPlayers", json(nullptr)), 0);
    int count = wantMax >= 1 && wantMax < 1e6 ? int(wantMax) : 0;
    r->maxPlayers = std::min(count ? count : (gMax ? gMax : 8), gMax ? gMax : 100);
    int least = wantMin >= 1 && wantMin < 1e6 ? int(wantMin) : 0;
    r->minPlayers = std::max(least ? least : (gMin ? gMin : 1), gMin);
    std::string code = r->code, token = r->token;
    log("[room] created " + code + " for " + appTag);
    rooms_[code] = std::move(r);
    return {{"status", 200}, {"ok", true}, {"body", {{"host", host}, {"code", code}, {"token", token}}}};
}

json Engine::roomInfo(const std::string& code, const std::string& host) {
    Room* r = room(code);
    if (!r) return nullptr;
    return {{"appId", r->appId}, {"appTag", r->appTag}, {"audienceEnabled", r->audienceEnabled}, {"code", r->code},
            {"host", host}, {"audienceHost", host}, {"locked", r->locked}, {"full", isFull(*r)},
            {"maxPlayers", r->maxPlayers}, {"minPlayers", r->minPlayers}, {"moderationEnabled", !r->moderatorPassword.empty()},
            {"passwordRequired", !r->password.empty()}, {"twitchLocked", false}, {"locale", "en"}, {"keepalive", false},
            {"controllerBranch", ""}};
}

json Engine::status() {
    json list = json::array();
    for (auto& [code, r] : rooms_) {
        list.push_back({{"code", code}, {"appTag", r->appTag}, {"players", playerCount(*r)},
                        {"host", r->host && r->host->connected}, {"audience", r->audienceCount}});
    }
    return {{"rooms", list}};
}

// ---------------- sending ----------------

void Engine::sendEcast(const ClientPtr& client, Room* r, json msg, const json& re) {
    if (!client || !client->send) return;
    msg["pc"] = r ? r->pc++ : 0;
    if (!re.is_null()) msg["re"] = re;
    client->send(dump(msg));
}

void Engine::sendOk(const ClientPtr& client, Room* r, const json& re) {
    sendEcast(client, r, {{"opcode", "ok"}, {"result", json::object()}}, re);
}

void Engine::sendError(const ClientPtr& client, Room* r, const json& re, int code, const std::string& extra) {
    std::string text = extra.empty() ? (kErrors.count(code) ? kErrors.at(code) : "error") : extra;
    sendEcast(client, r, {{"opcode", "error"}, {"result", {{"code", code}, {"msg", text}}}}, re);
}

ClientPtr Engine::clientOf(Room& r, int profileId) {
    if (r.host && r.host->profileId == profileId) return r.host->client;
    auto it = r.players.find(profileId);
    return it == r.players.end() ? nullptr : it->second.client;
}

std::string Engine::userIdOf(Room& r, int profileId) {
    if (r.host && r.host->profileId == profileId) return r.host->userId;
    auto it = r.players.find(profileId);
    return it == r.players.end() ? "" : it->second.userId;
}

Player* Engine::findByUserId(Room& r, const std::string& userId) {
    if (userId.empty()) return nullptr;
    if (r.host && r.host->userId == userId) return r.host.get();
    for (auto& [id, p] : r.players) if (p.userId == userId) return &p;
    return nullptr;
}

bool Engine::nameTaken(Room& r, const std::string& name) {
    if (r.host && r.host->name == name) return true;
    for (auto& [id, p] : r.players) if (p.name == name) return true;
    return false;
}

int Engine::playerCount(Room& r) {
    int n = 0;
    for (auto& [id, p] : r.players) if (p.role == "player") n++;
    return n;
}

void Engine::sendTo(Room& r, int profileId, const json& msg, const json& re) {
    ClientPtr c = clientOf(r, profileId);
    if (!c) return;
    sendEcast(c, &r, msg, re);   // Blobcast clients (stage 2) translate here.
}

void Engine::sendToHost(Room& r, const json& msg) {
    if (r.host && r.host->profileId) sendTo(r, r.host->profileId, msg);
}

void Engine::sendToAudience(Room& r, const json& msg) {
    for (auto& [id, c] : r.audienceClients) if (c) sendEcast(c, &r, msg, nullptr);
}

void Engine::sendToAll(Room& r, const json& msg) {
    sendToHost(r, msg);
    std::vector<int> ids;
    for (auto& [id, p] : r.players) ids.push_back(id);
    for (int id : ids) sendTo(r, id, msg);
    sendToAudience(r, msg);
}

void Engine::sendByAcl(Room& r, const std::vector<Rule>& acl, const json& msg, bool toHost) {
    if (toHost) sendToHost(r, msg);
    for (auto& [id, p] : r.players) if (aclVisible(acl, p.role, p.profileId)) sendTo(r, id, msg);
    if (r.audienceCount > 0 && aclVisible(acl, "audience", 0)) sendToAudience(r, msg);
}

// ---------------- entities ----------------

json Engine::getBody(Room& r, const std::string& key) {
    auto it = r.entities.find(key);
    if (it == r.entities.end()) return nullptr;
    Entity& e = it->second;
    json body = {{"key", key}};
    if (e.type == "number") { body["val"] = e.val; body["restrictions"] = e.restrictions; }
    else if (e.type == "object" || e.type == "text" || e.type == "doodle") body["val"] = e.val;
    else if (e.type == "audience/count-group") body["choices"] = e.extra.value("choices", json::object());
    else if (e.type == "audience/text-ring") body["elements"] = e.extra.value("elements", json::array());
    else if (e.type == "audience/g-counter" || e.type == "audience/pn-counter") body["count"] = e.extra.value("count", json(0));
    else if (e.type == "stack") body["size"] = e.extra.value("elements", json::array()).size();
    else if (e.type == "external-request") body["val"] = e.val;
    else if (!e.val.is_null()) body["val"] = e.val;
    body["version"] = e.version;
    body["from"] = e.from;
    return body;
}

void Engine::notify(Room& r, const std::string& key, bool notifyHost, int exceptProfileId) {
    auto it = r.entities.find(key);
    if (it == r.entities.end()) return;
    Entity& e = it->second;
    json msg = {{"opcode", e.type}, {"result", getBody(r, key)}};
    if (notifyHost) sendToHost(r, msg);
    for (auto& [id, p] : r.players) {
        if (p.profileId == exceptProfileId) continue;
        if (aclVisible(e.acl, p.role, p.profileId) && aclReadable(e.acl, p.role, p.profileId)) sendTo(r, id, msg);
    }
    // Audience: at most ~7 updates per second per key (many viewers x frequent edits).
    if (r.audienceCount > 0 && aclVisible(e.acl, "audience", 0) && aclReadable(e.acl, "audience", 0) && !r.audiencePush.count(key))
        r.audiencePush[key] = Clock::now() + std::chrono::milliseconds(150);
}

void Engine::applyContent(Entity& e, const json& content) {
    for (auto& [k, v] : content.items()) {
        if (k == "val") e.val = v;
        else if (k == "restrictions") e.restrictions = v.is_object() ? v : json(nullptr);
        else e.extra[k] = v;
    }
}

void Engine::createEntity(Room& r, const std::string& type, const std::string& key, const json& acl, const json& content) {
    Entity e;
    e.type = type;
    e.acl = parseAcl(acl.is_array() ? acl : json::array({"r *"}));
    applyContent(e, content);
    r.entities[key] = std::move(e);
}

void Engine::setEntity(Room& r, const std::string& type, const std::string& key, const json& acl, const json& content) {
    auto prev = r.entities.find(key);
    Entity e;
    e.type = type;
    e.version = prev != r.entities.end() ? prev->second.version + 1 : 1;
    // Without an explicit ACL keep the previous one: resetting to "r *" would expose private entities.
    if (acl.is_array()) e.acl = parseAcl(acl);
    else if (prev != r.entities.end()) e.acl = prev->second.acl;
    else e.acl = parseAcl(json::array({"r *"}));
    applyContent(e, content);
    r.entities[key] = std::move(e);
}

bool Engine::adjustNumber(Room& r, const std::string& key, const json& times, int from, double sign) {
    auto it = r.entities.find(key);
    if (it == r.entities.end() || it->second.type != "number") return false;
    Entity& e = it->second;
    double step = 1;
    if (finiteNumber(times)) step = times.get<double>();
    else if (e.restrictions.is_object() && finiteNumber(e.restrictions.value("increment", json(nullptr))) && e.restrictions["increment"].get<double>() != 0)
        step = e.restrictions["increment"].get<double>();
    double value = number(e.val, 0) + sign * step;
    if (!std::isfinite(value)) return false;
    if (e.restrictions.is_object()) {
        if (finiteNumber(e.restrictions.value("max", json(nullptr))) && value > e.restrictions["max"].get<double>()) value = e.restrictions["max"].get<double>();
        if (finiteNumber(e.restrictions.value("min", json(nullptr))) && value < e.restrictions["min"].get<double>()) value = e.restrictions["min"].get<double>();
    }
    e.val = numberValue(value);
    e.version++;
    if (from) e.from = from;
    return true;
}

std::string Engine::createArtifact(const std::string& category, const json& blob) {
    std::string safe;
    for (char c : category) if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') safe += c;
    std::string dir = storageDir + "/artifacts";
    ::mkdir(storageDir.c_str(), 0755);
    ::mkdir(dir.c_str(), 0755);
    std::string id = makeToken(32);
    if (FILE* f = std::fopen((dir + "/" + safe + "_" + id + ".json").c_str(), "wb")) {
        std::string text = dump(blob);
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
    return id;
}

// ---------------- connections ----------------

bool Engine::ecastConnect(const ClientPtr& c, const std::string& code, const std::map<std::string, std::string>& q) {
    auto param = [&](const char* name) { auto it = q.find(name); return it == q.end() ? std::string() : it->second; };
    Room* r = room(code);
    if (!r) {
        log("[ws] нет комнаты " + code + " — соединение отклонено");
        sendError(c, nullptr, nullptr, 2013);
        return false;
    }
    std::string role = param("role");
    auto deny = [&](int error) { sendError(c, r, nullptr, error); return false; };
    if (role != "host" && role != "player" && role != "moderator" && role != "audience") return deny(2014);
    std::string name = param("name");
    if (name.size() > 64) name = name.substr(0, 64);
    // A returning controller presents its profile id and secret (its user id).
    Player* returning = nullptr;
    if (!param("id").empty()) {
        try { auto it = r->players.find(std::stoi(param("id"))); if (it != r->players.end()) returning = &it->second; } catch (...) {}
    }
    bool resumed = returning && returning->role == role && param("secret") == returning->userId;
    std::string userId = resumed ? returning->userId : (safeId(param("user-id")) ? param("user-id") : makeToken(24));
    Player* existing = role == "audience" ? nullptr : findByUserId(*r, userId);
    if (role != "host" && existing && existing->role != role) return deny(2023);
    c->userId = userId;
    c->role = role;
    c->roomCode = code;
    if (role == "host") {
        if (param("host-token") != r->token) return deny(1002);
        c->isHost = true;
    } else if (role == "player") {
        bool reconnect = findByUserId(*r, userId) != nullptr;
        if (name.empty()) return deny(2019);
        if (std::find(r->banned.begin(), r->banned.end(), userId) != r->banned.end()) return deny(2023);
        if (!r->password.empty() && param("password") != r->password && !resumed) return deny(2023);
        if (r->locked && !reconnect) return deny(2009);
        if (isFull(*r) && !reconnect) return deny(2010);
    } else if (role == "moderator") {
        if (r->moderatorPassword.empty() || (param("password") != r->moderatorPassword && !resumed)) return deny(2023);
    } else if (role == "audience") {
        if (!r->audienceEnabled) return deny(2023);
        if (r->audienceCount >= 500) return deny(2010);
    }
    connect(*r, c, userId, name, role);
    log("[ecast] " + role + " вошёл в комнату " + code + (name.empty() ? "" : " (" + name + ")"));
    return true;
}

void Engine::connect(Room& r, const ClientPtr& c, const std::string& userId, std::string name, const std::string& role) {
    c->roomCode = r.code;
    c->isHost = role == "host";
    bool reconnect = false;
    int profileId = 0;
    ClientPtr oldClient;
    if (Player* prior = findByUserId(r, userId)) oldClient = prior->client;
    if (role == "host" && r.host) oldClient = r.host->client;

    if (role == "host") {
        reconnect = r.host && r.host->everConnected;
        if (!r.host) r.host = std::make_unique<Player>();
        profileId = r.host->profileId ? r.host->profileId : r.nextProfileId++;
        Player& self = *r.host;
        self.profileId = profileId; self.userId = userId; self.name = ""; self.role = "host";
        self.client = c; self.connected = true; self.everConnected = true;
    } else if (role == "audience") {
        r.audienceCount++;
        r.audienceClients[c->id] = c;
    } else {
        Player* existing = findByUserId(r, userId);
        reconnect = existing != nullptr;
        if (existing) {
            profileId = existing->profileId;
            existing->client = c;
            existing->connected = true;
            name = existing->name;
        } else {
            if (nameTaken(r, name)) { int i = 2; while (nameTaken(r, name + std::to_string(i))) i++; name += std::to_string(i); }
            profileId = r.nextProfileId++;
            Player self;
            self.profileId = profileId; self.userId = userId; self.name = name; self.role = role;
            self.client = c; self.connected = true;
            r.players[profileId] = self;
        }
    }
    c->profileId = profileId;
    if (oldClient && oldClient != c && oldClient->close) oldClient->close();

    json entities = json::object();
    for (auto& [key, e] : r.entities) {
        bool visible = role == "host" || aclVisible(e.acl, role, profileId);
        if (!visible) continue;
        json body = role == "host" || aclReadable(e.acl, role, profileId) ? getBody(r, key)
                                                                           : json{{"key", key}, {"version", e.version}, {"from", e.from}};
        entities[key] = json::array({e.type, body, {{"locked", e.locked || (role != "host" && aclLockedFor(e.acl, role, profileId))}}});
    }
    json here = nullptr, profile = nullptr;
    if (role != "audience") {
        here = json::object();
        std::vector<Player*> roster;
        if (r.host && r.host->profileId) roster.push_back(r.host.get());
        for (auto& [id, p] : r.players) roster.push_back(&p);
        for (Player* p : roster) {
            json roleObject = json::object();
            if ((role == "player" || role == "moderator") && (p->role == "player" || p->role == "moderator")) roleObject["name"] = p->name;
            json node = {{"id", p->profileId}, {"roles", {{p->role, roleObject}}}};
            if (p->banned) node["banned"] = json::object();
            if (p->profileId == profileId) profile = node;
            else here[std::to_string(p->profileId)] = node;
        }
    }
    json welcome = {{"opcode", "client/welcome"},
                    {"result", {{"id", profileId}, {"name", name}, {"secret", role == "host" ? r.token : userId},
                                {"reconnect", reconnect}, {"deviceId", ""}, {"entities", entities}, {"here", here}, {"profile", profile}}}};
    if (role == "audience") sendEcast(c, &r, welcome, nullptr);
    else sendTo(r, profileId, welcome);

    if (role == "host") {
        json m = {{"opcode", "client/connected"}, {"result", {{"id", profileId}, {"role", role}, {"reconnect", reconnect}, {"profile", profile}}}};
        for (auto& [id, p] : r.players) sendTo(r, id, m);
    } else if (role != "audience") {
        sendToHost(r, {{"opcode", "client/connected"},
                       {"result", {{"id", profileId}, {"userId", userId}, {"name", name}, {"role", role}, {"reconnect", reconnect}, {"profile", profile}}}});
    }
}

void Engine::closeRoom(Room& r, const std::string& why) {
    std::string code = r.code;
    json exit = {{"opcode", "room/exit"}, {"result", {{"cause", 5}}}};
    std::vector<ClientPtr> clients;
    for (auto& [id, p] : r.players) { if (p.client) { sendTo(r, id, exit); clients.push_back(p.client); } }
    for (auto& [id, c] : r.audienceClients) { if (c) { sendEcast(c, &r, exit, nullptr); clients.push_back(c); } }
    if (r.host && r.host->client) clients.push_back(r.host->client);
    log("[room] закрыта " + code + ": " + why);
    rooms_.erase(code);   // `r` is gone after this line
    for (auto& c : clients) if (c->close) c->close();
}

void Engine::disconnect(const ClientPtr& c) {
    Room* r = room(c->roomCode);
    if (!r) return;
    if (r->host && r->host->client == c) { closeRoom(*r, "хост вышел"); return; }
    for (auto& [id, p] : r->players) {
        if (p.client == c) {
            p.connected = false;
            p.client = nullptr;
            sendToHost(*r, {{"opcode", "client/disconnected"}, {"result", {{"id", p.profileId}, {"role", p.role}}}});
            return;
        }
    }
    auto it = r->audienceClients.find(c->id);
    if (it != r->audienceClients.end() && it->second == c) {
        r->audienceClients.erase(it);
        if (r->audienceCount > 0) r->audienceCount--;
    }
}

void Engine::tick() {
    std::lock_guard<std::mutex> lock(mu);
    auto now = Clock::now();
    std::vector<std::string> abandoned;
    for (auto& [code, r] : rooms_) {
        for (auto it = r->audiencePush.begin(); it != r->audiencePush.end();) {
            if (it->second > now) { ++it; continue; }
            std::string key = it->first;
            it = r->audiencePush.erase(it);
            auto e = r->entities.find(key);
            if (e == r->entities.end() || r->audienceCount == 0) continue;
            if (aclVisible(e->second.acl, "audience", 0) && aclReadable(e->second.acl, "audience", 0))
                sendToAudience(*r, {{"opcode", e->second.type}, {"result", getBody(*r, key)}});
        }
        // A room the game never joined only takes memory.
        if (!(r->host && r->host->everConnected) && now - r->createdAt > std::chrono::minutes(30)) abandoned.push_back(code);
    }
    for (auto& code : abandoned) if (Room* r = room(code)) closeRoom(*r, "игра не подключилась");
}

void Engine::closeAll() {
    std::lock_guard<std::mutex> lock(mu);
    std::vector<std::string> codes;
    for (auto& [code, r] : rooms_) codes.push_back(code);
    for (auto& code : codes) if (Room* r = room(code)) closeRoom(*r, "сервер остановлен");
}

// ---------------- messages ----------------

void Engine::ecastMessage(const ClientPtr& c, const std::string& text) {
    json msg = json::parse(text, nullptr, false);
    Room* r = room(c->roomCode);
    if (msg.is_discarded() || !msg.is_object()) return sendError(c, r, nullptr, 2001);
    if (!msg.contains("opcode") || !msg["opcode"].is_string() || msg["opcode"].get<std::string>().empty()) return sendError(c, r, nullptr, 2002);
    json seq = msg.value("seq", json(nullptr));
    if (!msg.contains("params") || !msg["params"].is_object()) return sendError(c, r, seq, 2004);
    try {
        dispatch(c, msg);
    } catch (const std::exception& error) {
        log(std::string("[ws] ошибка обработки '") + msg["opcode"].get<std::string>() + "': " + error.what());
        sendError(c, room(c->roomCode), seq, 1000);
    }
}

void Engine::dispatch(const ClientPtr& c, const json& msg) {
    Room* rp = room(c->roomCode);
    json seq = msg.value("seq", json(nullptr));
    if (!rp) return sendError(c, nullptr, seq, 2024);
    Room& r = *rp;
    bool current = c->role == "audience" ? (r.audienceClients.count(c->id) && r.audienceClients[c->id] == c) : clientOf(r, c->profileId) == c;
    if (!current) return sendError(c, &r, seq, 2024);
    std::string op = msg["opcode"].get<std::string>();
    const json& p = msg["params"];
    std::string type = op.substr(0, op.find('/'));
    std::string action = op.substr(op.rfind('/') + 1);
    auto hostOnly = [&]() { if (!c->isHost) { sendError(c, &r, seq, 2023); return false; } return true; };

    if (type == "audience") return dispatchAudience(c, r, msg);
    if (type == "stack") return dispatchStack(c, r, msg);
    if (type == "text-map" || type == "image") {
        log("[ws] " + op + " пока не поддерживается на Switch");
        return sendError(c, &r, seq, 2003, type + " entities are not available on Switch yet");
    }

    if (op == "room/lock" || op == "room/unlock") {
        if (!hostOnly()) return;
        r.locked = op == "room/lock";
        sendToAll(r, {{"opcode", op}, {"result", json::object()}});
    } else if (op == "room/set-password") {
        if (!hostOnly()) return;
        if (!p.contains("password") || !p["password"].is_string() || p["password"].get<std::string>().size() > 128) return sendError(c, &r, seq, 2004);
        r.password = p["password"].get<std::string>();
    } else if (op == "room/exit") {
        if (!hostOnly()) return;
        sendEcast(c, &r, {{"opcode", "room/exit"}, {"result", {{"cause", 5}}}}, seq);
        if (c->close) c->close();
        return;
    } else if (op == "room/get-audience") {
        if (!hostOnly()) return;
        sendEcast(c, &r, {{"opcode", "room/get-audience"}, {"result", {{"connections", r.audienceCount}}}}, seq);
        return;
    } else if (op == "room/start-audience") {
        if (!hostOnly()) return;
        r.audienceEnabled = true;
    } else if (op == "client/send") {
        if (!has(p, "to")) return sendError(c, &r, seq, 2004);
        int to = int(number(p["to"], -1));
        sendTo(r, to, {{"opcode", "client/send"}, {"result", {{"from", c->profileId}, {"body", p.value("body", json(nullptr))}}}});
    } else if (op == "client/kick") {
        if (!hostOnly()) return;
        int id = int(number(p.value("id", json(nullptr)), -1));
        auto it = r.players.find(id);
        if (it != r.players.end()) {
            Player target = it->second;
            bool ban = truthy(p.value("ban", json(false)));
            if (ban) r.banned.push_back(target.userId);
            sendTo(r, id, {{"opcode", "room/exit"}, {"result", {{"cause", ban ? 4 : 5}}}});
            r.players.erase(it);
            if (target.client && target.client->close) target.client->close();
            sendToHost(r, {{"opcode", "client/kicked"}, {"result", {{"id", id}, {"role", target.role}, {"reason", p.value("reason", json(nullptr))}, {"banned", ban}}}});
            sendToHost(r, {{"opcode", "client/disconnected"}, {"result", {{"id", id}, {"role", target.role}}}});
        }
    } else if (op == "drop") {
        if (!hostOnly()) return;
        std::string key = str(p, "key");
        auto it = r.entities.find(key);
        if (it == r.entities.end()) return sendError(c, &r, seq, 2005, "no known entity with key " + key);
        auto acl = it->second.acl;
        r.entities.erase(it);
        r.audiencePush.erase(key);
        sendByAcl(r, acl, {{"opcode", "drop"}, {"result", {{"key", key}}}}, true);
    } else if (op == "echo") {
        if (!hostOnly()) return;
        sendToAll(r, {{"opcode", "echo"}, {"result", {{"message", p.value("message", json(nullptr))}}}});
    } else if (op == "object/echo" || op == "text/echo") {
        if (!hostOnly()) return;
        if (!p.contains("message") || (type == "text" && !p["message"].is_string())) return sendError(c, &r, seq, 2004);
        json payload = {{"opcode", op}, {"result", {{"message", p["message"]}}}};
        for (auto& [id, player] : r.players) sendTo(r, id, payload);
        sendToAudience(r, payload);
        sendEcast(c, &r, payload, seq);
        return;
    } else if (op == "lock") {
        // Controllers lock their own answers on submit; the host may lock anything.
        std::string key = str(p, "key");
        auto it = r.entities.find(key);
        if (it == r.entities.end()) return sendError(c, &r, seq, 2005, "no known entity with key " + key);
        if (!c->isHost) {
            if (aclLockedFor(it->second.acl, c->role, c->profileId)) return sendError(c, &r, seq, 2023);
            if (it->second.locked) return sendError(c, &r, seq, 2028);
        }
        it->second.locked = true;
        sendByAcl(r, it->second.acl, {{"opcode", "lock"}, {"result", {{"key", key}, {"from", c->profileId}}}}, true);
    } else if (op == "game/started" || op == "game/metric" || op == "game/ended" || op == "text/filter") {
        if (!hostOnly()) return;
        if (op == "game/started") r.gameStarted = true;
    } else if (op == "artifact/create") {
        if (!hostOnly()) return;
        if (!has(p, "blob") || !has(p, "appId") || !has(p, "categoryId")) return sendError(c, &r, seq, 2004);
        std::string category = p["categoryId"].is_string() ? p["categoryId"].get<std::string>() : p["categoryId"].dump();
        std::string id = createArtifact(category, p["blob"]);
        json resp = {{"opcode", "artifact"}, {"result", {{"artifactId", id}, {"categoryId", p["categoryId"]}, {"rootId", "jbg-blobcast-artifacts"},
                                                         {"key", orDefault(p, "key", "")}, {"isProfane", false}, {"isTextFlagged", false}}}};
        sendEcast(c, &r, resp, seq);
        sendByAcl(r, parseAcl(json::array({"r *"})), resp, false);
        return;
    } else if (op == "external-request/create") {
        if (!hostOnly()) return;
        // Dodo Re Mi rendering is not available on Switch: settle the request so the game does not wait.
        sendOk(c, &r, seq);
        std::string key = str(p, "key");
        if (key.rfind("render", 0) == 0) {
            json acl = p.contains("acl") && p["acl"].is_array() ? p["acl"] : json::array({"rw role:host"});
            setEntity(r, "external-request", key, acl, {{"val", {{"service", p.value("service", json(nullptr))}, {"status", "error"}, {"progress", 1}, {"response", nullptr}}}});
            notify(r, key, true, 0);
            log("[dodo] рендер Додо Ре Ми на Switch не поддерживается — игра получит отказ");
        }
        return;
    } else if (type == "object" || type == "text" || type == "number" || type == "doodle") {
        if (!handleEntity(c, r, msg, type, action)) return;
    } else {
        log("[ws] неизвестный опкод от " + (c->role.empty() ? std::string("?") : c->role) + ": " + op + " → ok");
        return sendOk(c, &r, seq);
    }
    if (!isNoOk(op)) sendOk(c, &r, seq);
}

int Engine::handleEntity(const ClientPtr& c, Room& r, const json& msg, const std::string& type, const std::string& action) {
    const json& p = msg["params"];
    json seq = msg.value("seq", json(nullptr));
    std::string key = str(p, "key");
    if (key.empty() || !validAcl(p.value("acl", json(nullptr)))) { sendError(c, &r, seq, 2004); return 0; }
    auto it = r.entities.find(key);
    Entity* e = it == r.entities.end() ? nullptr : &it->second;
    if (e && e->type != type && action != "set") { sendError(c, &r, seq, 2004); return 0; }
    if (type == "number") {
        for (const char* field : {"val", "times", "increment", "min", "max"}) {
            if (has(p, field) && !finiteNumber(p[field])) { sendError(c, &r, seq, 2004); return 0; }
        }
        if (has(p, "min") && has(p, "max") && p["min"].get<double>() > p["max"].get<double>()) { sendError(c, &r, seq, 2004); return 0; }
    }
    if (action == "get") {
        if (!e) { sendError(c, &r, seq, 2005, "no known entity with key " + key); return 0; }
        if (!c->isHost && !(aclVisible(e->acl, c->role, c->profileId) && aclReadable(e->acl, c->role, c->profileId))) { sendError(c, &r, seq, 2023); return 0; }
        sendEcast(c, &r, {{"opcode", type}, {"result", getBody(r, key)}}, seq);
        return 1;
    }
    if (action == "create" || action == "set") {
        if (!c->isHost) { sendError(c, &r, seq, 2023); return 0; }
        if (action == "create" && e) { sendError(c, &r, seq, 2006); return 0; }
        if (!e && r.entities.size() >= 20000) { sendError(c, &r, seq, 2004, "too many entities"); return 0; }
        json acl = p.value("acl", json(nullptr));
        if (action == "create") createEntity(r, type, key, acl, buildContent(type, action, p));
        else setEntity(r, type, key, acl, buildContent(type, action, p));
        e = &r.entities[key];
    } else {
        if (!e) { sendError(c, &r, seq, 2005, "no known entity with key " + key); return 0; }
        if (!c->isHost && (e->locked || aclLockedFor(e->acl, c->role, c->profileId))) { sendError(c, &r, seq, 2028); return 0; }
        if (type == "doodle" && action == "stroke") {
            if (has(p, "points") && !p["points"].is_array()) { sendError(c, &r, seq, 2004); return 0; }
            if (e->val.is_object()) {
                json& lines = e->val["lines"];
                if (!lines.is_array()) lines = json::array();
                if ((has(p, "points") && p["points"].size() > 20000) || lines.size() >= 10000) { sendError(c, &r, seq, 2004, "drawing is too large"); return 0; }
                lines.push_back({{"color", orDefault(p, "color", "#ffffff")}, {"weight", orDefault(p, "weight", 0)}, {"layer", orDefault(p, "layer", 0)},
                                 {"points", orDefault(p, "points", json::array())}, {"brush", p.value("brush", json(nullptr))}});
            }
            e->version++;
            e->from = c->profileId;
        } else if (type == "doodle" && action == "undo") {
            if (e->val.is_object() && e->val["lines"].is_array() && !e->val["lines"].empty()) e->val["lines"].erase(e->val["lines"].size() - 1);
            e->version++;
            e->from = c->profileId;
        } else if (type == "number" && (action == "increment" || action == "decrement")) {
            json times = has(p, "times") ? p["times"] : p.value("val", json(nullptr));
            if (!adjustNumber(r, key, times, c->profileId, action == "increment" ? 1 : -1)) { sendError(c, &r, seq, 2004); return 0; }
        } else if (action == "update") {
            if (!p.contains("val")) { sendError(c, &r, seq, 2004); return 0; }
            applyContent(*e, buildContent(type, action, p));
            e->version++;
            e->from = c->profileId;
        } else {
            sendError(c, &r, seq, 2003);
            return 0;
        }
    }
    if (type == "doodle" && (action == "stroke" || action == "undo") && e->val.is_object() && truthy(e->val.value("live", json(false)))) {
        const json& lines = e->val["lines"];
        int index = int(lines.size());
        json payload = {{"key", key}, {"from", c->profileId}, {"index", index}};
        std::string opcode = "doodle/line/removed";
        if (action == "stroke") { opcode = "doodle/line"; index--; payload["index"] = index; payload["val"] = lines[size_t(index)]; }
        json message = {{"opcode", opcode}, {"result", payload}};
        if (!c->isHost) sendToHost(r, message);
        for (auto& [id, player] : r.players)
            if (player.profileId != c->profileId && aclReadable(e->acl, player.role, player.profileId)) sendTo(r, id, message);
        if (aclReadable(e->acl, "audience", 0)) sendToAudience(r, message);
    }
    if (!(type == "doodle" && action != "create")) notify(r, key, !c->isHost, c->profileId);
    return 1;
}

void Engine::dispatchAudience(const ClientPtr& c, Room& r, const json& msg) {
    const json& p = msg["params"];
    json seq = msg.value("seq", json(nullptr));
    std::string op = msg["opcode"].get<std::string>();
    auto fail = [&](int code) { sendError(c, &r, seq, code); };
    size_t last = op.rfind('/');
    if (std::count(op.begin(), op.end(), '/') != 2) return fail(2003);
    std::string type = op.substr(0, last), action = op.substr(last + 1);
    if (type != "audience/count-group" && type != "audience/text-ring" && type != "audience/g-counter" && type != "audience/pn-counter") return fail(2003);
    std::string key = str(p, "name");
    if (key.empty()) key = str(p, "key");
    if (key.empty()) return fail(2004);
    auto it = r.entities.find(key);
    Entity* e = it == r.entities.end() ? nullptr : &it->second;
    auto choiceName = [](const json& value, std::string& out) {
        if (value.is_string()) { out = value.get<std::string>(); return true; }
        if (finiteNumber(value)) { out = numberValue(value.get<double>()).dump(); return true; }
        return false;
    };
    if (action == "create") {
        if (!c->isHost) return fail(2023);
        if (e) return fail(2006);
        if (!validAcl(p.value("acl", json(nullptr)))) return fail(2004);
        json content = json::object();
        if (type == "audience/count-group") {
            json choices = json::object();
            const json options = p.value("options", json(nullptr));
            if (options.is_array()) {
                for (auto& option : options) { std::string name; if (!choiceName(option, name)) return fail(2004); choices[name] = 0; }
            } else if (options.is_object()) {
                for (auto& [name, value] : options.items()) { double n; if (!safeInteger(value, n) || n < 0) return fail(2004); choices[name] = numberValue(n); }
            } else return fail(2004);
            content["choices"] = choices;
        } else if (type == "audience/text-ring") {
            double limit;
            if (!safeInteger(orDefault(p, "limit", 1000), limit) || limit < 1 || limit > 100000) return fail(2004);
            content["elements"] = json::array();
            content["limit"] = numberValue(limit);
        } else {
            double count;
            if (!safeInteger(orDefault(p, "count", 0), count) || (type == "audience/g-counter" && count < 0)) return fail(2004);
            content["count"] = numberValue(count);
        }
        Entity created;
        created.type = type;
        created.acl = parseAcl(p.contains("acl") && p["acl"].is_array() ? p["acl"] : json::array({"rw role:audience"}));
        created.extra = content;
        r.entities[key] = created;
    } else {
        if (!e) return fail(2005);
        if (e->type != type) return fail(2004);
        if (action == "get") {
            if (!c->isHost && !aclReadable(e->acl, c->role, c->profileId)) return fail(2023);
            sendEcast(c, &r, {{"opcode", type}, {"result", getBody(r, key)}}, seq);
            return;
        }
        if (!c->isHost && (e->locked || aclLockedFor(e->acl, c->role, c->profileId))) return fail(2028);
        if (type == "audience/text-ring") {
            if (action != "push") return fail(2003);
            if (!p.contains("text") || !p["text"].is_string()) return fail(2004);
            json& elements = e->extra["elements"];
            elements.push_back(p["text"]);
            size_t limit = size_t(number(e->extra.value("limit", json(1000)), 1000));
            while (elements.size() > limit) elements.erase(elements.begin());
        } else {
            double times;
            if (!safeInteger(orDefault(p, "times", 1), times) || times < 0) return fail(2004);
            if (type == "audience/count-group") {
                if (action != "increment") return fail(2003);
                std::string vote;
                if (!choiceName(p.value("vote", json(nullptr)), vote)) return fail(2004);
                json& choices = e->extra["choices"];
                if (!choices.is_object() || !choices.contains(vote)) return fail(2004);
                double count;
                if (!safeInteger(numberValue(number(choices[vote], 0) + times), count)) return fail(2004);
                choices[vote] = numberValue(count);
            } else {
                if (action != "increment" && !(action == "decrement" && type == "audience/pn-counter")) return fail(2003);
                if (action == "decrement") times = -times;
                double count;
                if (!safeInteger(numberValue(number(e->extra.value("count", json(0)), 0) + times), count)) return fail(2004);
                e->extra["count"] = numberValue(count);
            }
        }
        e->version++;
        e->from = c->profileId;
    }
    notify(r, key, !c->isHost, c->profileId);
    sendOk(c, &r, seq);
}

void Engine::dispatchStack(const ClientPtr& c, Room& r, const json& msg) {
    const json& p = msg["params"];
    json seq = msg.value("seq", json(nullptr));
    std::string action = msg["opcode"].get<std::string>().substr(6);
    auto fail = [&](int code, const std::string& text = "") { sendError(c, &r, seq, code, text); };
    if (action != "create" && action != "push" && action != "pushbulk" && action != "peek" && action != "pop") return fail(2003);
    std::string key = str(p, "key");
    if (key.empty() || key.size() > 512) return fail(2004);
    auto it = r.entities.find(key);
    Entity* e = it == r.entities.end() ? nullptr : &it->second;
    if (action == "create") {
        if (!c->isHost) return fail(2023);
        if (e) return fail(2006);
        if (!validAcl(p.value("acl", json(nullptr)))) return fail(2004);
        createEntity(r, "stack", key, p.value("acl", json(nullptr)), {{"elements", json::array()}});
        notify(r, key, false, c->profileId);
        return sendOk(c, &r, seq);
    }
    if (!e) return fail(2005, "no known entity with key " + key);
    if (e->type != "stack") return fail(2004);
    json& elements = e->extra["elements"];
    if (!elements.is_array()) elements = json::array();
    if (action == "peek") {
        if (!c->isHost && !(aclVisible(e->acl, c->role, c->profileId) && aclReadable(e->acl, c->role, c->profileId))) return fail(2023);
        double size = 1;
        if (has(p, "size") && (!safeInteger(p["size"], size) || size < 0)) return fail(2004);
        size_t n = std::min(size_t(size), elements.size());
        json vals = json::array();
        for (size_t i = 0; i < n; i++) vals.push_back(elements[elements.size() - 1 - i]);
        return sendEcast(c, &r, {{"opcode", "stack/elements"}, {"result", {{"key", key}, {"vals", vals}}}}, seq);
    }
    if (!c->isHost && (e->locked || aclLockedFor(e->acl, c->role, c->profileId))) return fail(2028);
    if (action == "pop") {
        if (elements.empty()) return fail(2004, "stack " + key + " is empty");
        json val = elements.back();
        elements.erase(elements.size() - 1);
        e->version++;
        e->from = c->profileId;
        sendEcast(c, &r, {{"opcode", "stack/element"}, {"result", {{"key", key}, {"val", val}}}}, seq);
        return notify(r, key, !c->isHost, c->profileId);
    }
    json vals;
    if (action == "push") {
        if (!has(p, "val")) return fail(2004);
        vals = json::array({p["val"]});
    } else {
        if (!p.contains("vals") || !p["vals"].is_array()) return fail(2004);
        vals = p["vals"];
    }
    if (elements.size() + vals.size() > 10000) return fail(2004, "stack " + key + " is full");
    for (auto& v : vals) elements.push_back(v);
    e->version++;
    e->from = c->profileId;
    notify(r, key, !c->isHost, c->profileId);
    sendOk(c, &r, seq);
}

}  // namespace lbx
