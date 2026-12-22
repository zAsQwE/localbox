#include "game_patch.hpp"
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <zlib.h>

namespace app {
namespace {
using Bytes = std::string;
struct Reader {
    const Bytes &b;
    size_t p = 0;
    void need(size_t n) const {
        if (p > b.size() || n > b.size() - p)
            throw std::runtime_error("повреждён SWF/ABC");
    }
    unsigned u8() {
        need(1);
        return uint8_t(b[p++]);
    }
    unsigned u16() {
        unsigned v = u8();
        return v | (u8() << 8);
    }
    uint32_t u32() {
        uint32_t v = u16();
        return v | (uint32_t(u16()) << 16);
    }
    unsigned var() {
        unsigned v = 0;
        for (unsigned i = 0; i < 5; i++) {
            unsigned c = u8();
            v |= (c & 127) << (7 * i);
            if (!(c & 128))
                return v;
        }
        throw std::runtime_error("неверный ABC integer");
    }
    unsigned count() {
        unsigned n = var();
        if (n > 1000000)
            throw std::runtime_error("слишком большая таблица ABC");
        return n;
    }
    void skip(size_t n) {
        need(n);
        p += n;
    }
};
Bytes var(unsigned n) {
    Bytes out;
    do {
        unsigned c = n & 127;
        n >>= 7;
        out += char(c | (n ? 128 : 0));
    } while (n);
    return out;
}
void le32(Bytes &b, uint32_t n) {
    for (int i = 0; i < 4; i++)
        b += char(n >> (i * 8));
}
void traits(Reader &r, std::vector<std::pair<unsigned, unsigned>>* methodTraits = nullptr) {
    unsigned n = r.count();
    while (n--) {
        unsigned name = r.var();
        unsigned kind = r.u8();
        switch (kind & 15) {
        case 0:
        case 6:
            r.var();
            r.var();
            if (r.var())
                r.u8();
            break;
        case 1:
        case 2:
        case 3: {
            r.var();
            unsigned method = r.var();
            if (methodTraits) methodTraits->push_back({name, method});
            break;
        }
        case 4:
        case 5:
            r.var();
            r.var();
            break;
        default:
            throw std::runtime_error("неизвестный ABC trait");
        }
        if (kind & 64) {
            unsigned m = r.count();
            while (m--)
                r.var();
        }
    }
}
struct Default {
    size_t start = 0, end = 0;
    unsigned value = 0, kind = 0, param = 0;
};
bool patchAbc(const Bytes &abc, Bytes &out, unsigned &changed, bool &websocket) {
    Reader r{abc};
    r.u16();
    if (r.u16() != 46)
        return false;
    for (int table = 0; table < 2; table++) {
        unsigned n = r.count();
        for (unsigned i = 1; i < n; i++)
            r.var();
    }
    unsigned doubles = r.count();
    if (doubles > 1)
        r.skip(size_t(doubles - 1) * 8);
    size_t countStart = r.p;
    unsigned count = r.count();
    size_t countEnd = r.p;
    std::vector<Bytes> strings(std::max(1u, count));
    for (unsigned i = 1; i < count; i++) {
        unsigned n = r.count();
        r.need(n);
        strings[i] = abc.substr(r.p, n);
        r.skip(n);
    }
    size_t stringEnd = r.p;
    unsigned n = r.count();
    std::vector<unsigned> namespaces(std::max(1u, n));
    for (unsigned i = 1; i < n; i++) {
        r.u8();
        namespaces[i] = r.var();
    }
    n = r.count();
    for (unsigned i = 1; i < n; i++) {
        unsigned m = r.count();
        while (m--)
            r.var();
    }
    n = r.count();
    std::vector<std::pair<unsigned, unsigned>> names(std::max(1u, n));
    for (unsigned i = 1; i < n; i++) {
        switch (r.u8()) {
        case 7:
        case 13: {
            unsigned ns = r.var(), name = r.var();
            names[i] = {ns, name};
            break;
        }
        case 15:
        case 16:
        case 27:
        case 28:
            r.var();
            break;
        case 17:
        case 18:
            break;
        case 9:
        case 14:
            r.var();
            r.var();
            break;
        case 29: {
            r.var();
            unsigned m = r.count();
            while (m--)
                r.var();
            break;
        }
        default:
            throw std::runtime_error("неизвестный ABC multiname");
        }
    }
    unsigned methods = r.count();
    std::vector<std::vector<Default>> defaults(methods);
    std::vector<unsigned> params(methods);
    for (unsigned m = 0; m < methods; m++) {
        unsigned pc = r.count();
        params[m] = pc;
        r.var();
        for (unsigned i = 0; i < pc; i++)
            r.var();
        r.var();
        unsigned flags = r.u8();
        if (flags & 8) {
            unsigned opts = r.count();
            if (opts > pc)
                throw std::runtime_error("неверные параметры ABC");
            for (unsigned i = 0; i < opts; i++) {
                Default d;
                d.start = r.p;
                d.value = r.var();
                d.end = r.p;
                d.kind = r.u8();
                d.param = pc - opts + i;
                defaults[m].push_back(d);
            }
        }
        if (flags & 128)
            for (unsigned i = 0; i < pc; i++)
                r.var();
    }
    n = r.count();
    while (n--) {
        r.var();
        unsigned m = r.count();
        for (unsigned i = 0; i < m * 2; i++)
            r.var();
    }
    n = r.count();
    bool found = false;
    std::vector<unsigned> overrides;
    auto localName = [&](unsigned name) -> Bytes {
        return name < names.size() && names[name].second < strings.size() ? strings[names[name].second] : Bytes();
    };
    auto classIs = [&](unsigned name, const char* ns, const char* cls) {
        return name < names.size() && names[name].first < namespaces.size() &&
               namespaces[names[name].first] < strings.size() && strings[namespaces[names[name].first]] == ns &&
               localName(name) == cls;
    };
    Default target;
    for (unsigned i = 0; i < n; i++) {
        unsigned name = r.var();
        r.var();
        unsigned flags = r.u8();
        if (flags & 8)
            r.var();
        unsigned interfaces = r.count();
        while (interfaces--)
            r.var();
        unsigned init = r.var();
        if (name < names.size() && names[name].first < namespaces.size() && names[name].second < strings.size()) {
            unsigned ns = namespaces[names[name].first];
            if (ns < strings.size() && strings[ns] == "jackboxgames.ecast" &&
                strings[names[name].second] == "WSClient") {
                if (found || init >= methods || params[init] != 8)
                    throw std::runtime_error("неподдерживаемая сигнатура WSClient");
                for (auto d : defaults[init])
                    if (d.param == 6 && d.kind == 1 && d.value < strings.size() &&
                        (strings[d.value] == "wss" || strings[d.value] == "ws")) {
                        target = d;
                        found = true;
                    }
                if (!found)
                    throw std::runtime_error("неподдерживаемая схема WSClient");
            }
        }
        std::vector<std::pair<unsigned, unsigned>> instanceMethods;
        traits(r, &instanceMethods);
        if (classIs(name, "jackboxgames.utils", "BuildConfig")) {
            for (auto [traitName, method] : instanceMethods)
                if (localName(traitName) == "_getEcastServerOverride") {
                    if (method >= methods || params[method] != 0 ||
                        std::find(overrides.begin(), overrides.end(), method) != overrides.end())
                        throw std::runtime_error("неподдерживаемая сигнатура BuildConfig");
                    overrides.push_back(method);
                }
        }
    }
    if (!found && overrides.empty()) return false;
    struct Edit { size_t start, length; Bytes bytes; };
    std::vector<Edit> edits;
    // class_info (same count as instance_info), then script_info.
    for (unsigned i = 0; i < n; ++i) { r.var(); traits(r); }
    unsigned scripts = r.count();
    for (unsigned i = 0; i < scripts; ++i) { r.var(); traits(r); }
    unsigned bodies = r.count(), overrideBodies = 0;
    for (unsigned i = 0; i < bodies; ++i) {
        unsigned method = r.var();
        size_t start = r.p;
        r.var(); // max_stack
        unsigned locals = r.var(), scope = r.var();
        r.var(); // max_scope_depth
        unsigned length = r.count();
        size_t codeStart = r.p;
        r.skip(length);
        unsigned exceptions = r.count();
        for (unsigned j = 0; j < exceptions; ++j)
            for (int k = 0; k < 5; ++k) r.var();
        size_t end = r.p;
        traits(r);
        if (std::find(overrides.begin(), overrides.end(), method) != overrides.end()) {
            ++overrideBodies;
            if (locals < 1) throw std::runtime_error("повреждён BuildConfig");
            // Saved game preferences override config.jet, including an old official Ecast address.
            // Returning undefined makes BuildConfig use the patched config instead. No save-data edits.
            const Bytes code("\x21\x48", 2); // pushundefined; returnvalue
            if (length != code.size() || abc.compare(codeStart, length, code) || exceptions) {
                edits.push_back({start, end - start, var(1) + var(locals) + var(scope) + var(scope) + var(2) + code + var(0)});
                ++changed;
            }
        }
    }
    if (overrideBodies != overrides.size() || r.p != abc.size())
        throw std::runtime_error("неполная таблица методов ABC");
    websocket = found;
    if (found && strings[target.value] != "ws") {
        auto it = std::find(strings.begin(), strings.end(), "ws");
        unsigned index = unsigned(it - strings.begin());
        edits.push_back({target.start, target.end - target.start, var(index)});
        if (it == strings.end()) {
            edits.push_back({stringEnd, 0, var(2) + "ws"});
            edits.push_back({countStart, countEnd - countStart, var(unsigned(strings.size() + 1))});
        }
        ++changed;
    }
    out = abc;
    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) { return a.start > b.start; });
    for (const auto& e : edits) out.replace(e.start, e.length, e.bytes);
    return true;
}
} // namespace
bool patchSwf(const std::string &input, std::string &output, unsigned &changed, std::string &error) {
    changed = 0;
    try {
        if (input.size() < 12 || (input.compare(0, 3, "FWS") && input.compare(0, 3, "CWS"))) {
            error = "поддерживаются только FWS/CWS";
            return false;
        }
        Reader header{input};
        header.skip(4);
        unsigned length = header.u32();
        if (length < 12 || length > 64 * 1024 * 1024)
            throw std::runtime_error("неверный размер SWF");
        Bytes swf = input;
        bool compressed = input[0] == 'C';
        if (compressed) {
            Bytes body(length - 8, '\0');
            uLongf size = body.size();
            if (uncompress(reinterpret_cast<Bytef *>(body.data()), &size,
                           reinterpret_cast<const Bytef *>(input.data() + 8), input.size() - 8) != Z_OK ||
                size != body.size())
                throw std::runtime_error("повреждён сжатый SWF");
            swf = input.substr(0, 8) + body;
        } else if (swf.size() != length)
            throw std::runtime_error("неверная длина SWF");
        Reader r{swf};
        r.p = 8;
        unsigned bits = r.u8() >> 3;
        r.p = 8;
        r.skip((5 + 4 * bits + 7) / 8 + 4);
        Bytes result = swf.substr(0, r.p);
        bool found = false, ended = false;
        while (r.p < swf.size()) {
            size_t start = r.p;
            unsigned tag = r.u16(), code = tag >> 6, length = tag & 63;
            if (length == 63)
                length = r.u32();
            r.need(length);
            Bytes payload = swf.substr(r.p, length);
            r.skip(length);
            if (code == 82) {
                size_t nameEnd = payload.find('\0', 4);
                if (nameEnd == Bytes::npos)
                    throw std::runtime_error("повреждён DoABC");
                Bytes patched;
                unsigned edits = 0;
                bool websocket = false;
                if (patchAbc(payload.substr(nameEnd + 1), patched, edits, websocket)) {
                    found = found || websocket;
                    changed += edits;
                    payload = payload.substr(0, nameEnd + 1) + patched;
                    unsigned record = (82 << 6) | 63;
                    result += char(record);
                    result += char(record >> 8);
                    le32(result, uint32_t(payload.size()));
                    result += payload;
                } else
                    result += swf.substr(start, r.p - start);
            } else
                result += swf.substr(start, r.p - start);
            if (code == 0) {
                ended = true;
                break;
            }
        }
        if (!ended)
            throw std::runtime_error("SWF без End tag");
        if (!found) {
            error = "совместимый WSClient не найден";
            return false;
        }
        result += swf.substr(r.p);
        Bytes size;
        le32(size, uint32_t(result.size()));
        result.replace(4, 4, size);
        if (compressed) {
            Bytes body(compressBound(result.size() - 8), '\0');
            uLongf n = body.size();
            if (compress2(reinterpret_cast<Bytef *>(body.data()), &n,
                          reinterpret_cast<const Bytef *>(result.data() + 8), result.size() - 8, 6) != Z_OK)
                throw std::runtime_error("не удалось сжать SWF");
            body.resize(n);
            output = result.substr(0, 8) + body;
        } else
            output = result;
        return true;
    } catch (const std::exception &ex) {
        error = ex.what();
        return false;
    }
}
} // namespace app
