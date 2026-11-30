#include "polpo/wids/sentinella.h"

#include <algorithm>
#include <cstdio>

namespace polpo {
namespace wids {
namespace {

constexpr size_t kSeenBits = 8192;
constexpr size_t kMaxDeauthTrackers = 16;
constexpr size_t kMaxCooldowns = 32;
constexpr uint32_t kChannelStaleMs = 10000;  // dopo 10 s senza conferme il canale di una rete può cambiare

bool elapsed_at_least(uint32_t now, uint32_t since, uint32_t ms) { return now - since >= ms; }

uint8_t level(Auth a) { return static_cast<uint8_t>(a); }

}  // namespace

const char* alarm_type_name(AlarmType t) {
    switch (t) {
        case AlarmType::Deauth: return "deauth";
        case AlarmType::Twin: return "twin";
        case AlarmType::Impostor: return "impostor";
        default: return "beacon_flood";
    }
}

Sentinella::Sentinella() { reset(0); }

void Sentinella::reset(uint32_t now_ms) {
    nets_.clear();
    alarms_.clear();
    deauths_.clear();
    cooldowns_.clear();
    seen_.assign(kSeenBits / 8, 0);
    flood_n_ = flood_head_ = 0;
    frames_ = 0;
    std::fill(std::begin(channel_frames_), std::end(channel_frames_), 0u);
    start_ms_ = now_ms;
    learn_until_ms_ = now_ms + kLearnMs;
    seq_ = 0;
}

void Sentinella::relearn(uint32_t now_ms) {
    learn_until_ms_ = now_ms + kLearnMs;
    flood_n_ = flood_head_ = 0;
}

void Sentinella::set_mine(std::vector<MyNetwork> mine) {
    if (mine.size() > kMaxMine) mine.resize(kMaxMine);
    for (auto& m : mine)
        if (m.bssids.size() > kMaxMineBssids) m.bssids.resize(kMaxMineBssids);
    mine_ = std::move(mine);
}

Network* Sentinella::find(const Bssid& b) {
    for (auto& n : nets_)
        if (n.bssid == b) return &n;
    return nullptr;
}

bool Sentinella::seen_before(const Bssid& b) {
    uint64_t h = 1469598103934665603ull;  // FNV-1a a 64 bit
    for (uint8_t x : b) h = (h ^ x) * 1099511628211ull;
    const uint32_t h1 = static_cast<uint32_t>(h), h2 = static_cast<uint32_t>(h >> 32) | 1u;
    bool all = true;
    for (uint32_t k = 0; k < 3; ++k) {
        const uint32_t bit = (h1 + k * h2) % kSeenBits;
        uint8_t& cell = seen_[bit / 8];
        const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
        if (!(cell & mask)) all = false;
        cell |= mask;
    }
    return all;
}

bool Sentinella::allow(AlarmType t, const Bssid& b, uint32_t now_ms) {
    Cooldown* oldest = nullptr;
    for (auto& c : cooldowns_) {
        if (c.type == t && c.bssid == b) {
            if (!elapsed_at_least(now_ms, c.ms, kCooldownMs)) return false;
            c.ms = now_ms;
            return true;
        }
        if (!oldest || now_ms - c.ms > now_ms - oldest->ms) oldest = &c;
    }
    if (cooldowns_.size() < kMaxCooldowns) cooldowns_.push_back({t, b, now_ms});
    else *oldest = {t, b, now_ms};
    return true;
}

void Sentinella::raise(std::vector<Alarm>& out, AlarmType t, const std::string& ssid, const Bssid& b, uint8_t channel,
                       uint32_t count, int8_t rssi, uint32_t now_ms) {
    Alarm a;
    a.type = t;
    a.ssid = ssid;
    a.bssid = b;
    a.channel = channel;
    a.count = count;
    a.rssi = rssi;
    a.t_ms = now_ms - start_ms_;
    a.seq = ++seq_;
    alarms_.push_back(a);
    if (alarms_.size() > kMaxAlarms) alarms_.erase(alarms_.begin());
    out.push_back(std::move(a));
}

std::vector<Alarm> Sentinella::feed(const MgmtFrame& f, int8_t rssi, uint8_t channel, uint32_t now_ms) {
    std::vector<Alarm> out;
    ++frames_;
    if (channel >= 1 && channel <= kChannels) ++channel_frames_[channel];
    if (f.kind == FrameKind::Deauth || f.kind == FrameKind::Disassoc) on_deauth(f, rssi, channel, now_ms, out);
    else on_beacon(f, rssi, channel, now_ms, out);
    return out;
}

std::vector<Alarm> Sentinella::feed_raw(const uint8_t* data, size_t len, int8_t rssi, uint8_t channel, uint32_t now_ms) {
    MgmtFrame f;
    if (!parse_mgmt(data, len, f)) return {};
    return feed(f, rssi, channel, now_ms);
}

void Sentinella::on_deauth(const MgmtFrame& f, int8_t rssi, uint8_t channel, uint32_t now_ms, std::vector<Alarm>& out) {
    Bssid b;
    std::copy(f.bssid, f.bssid + 6, b.begin());
    Deauths* d = nullptr;
    for (auto& x : deauths_)
        if (x.bssid == b) d = &x;
    if (!d) {
        if (deauths_.size() >= kMaxDeauthTrackers) {
            auto oldest = std::min_element(deauths_.begin(), deauths_.end(), [now_ms](const Deauths& a, const Deauths& c) {
                return now_ms - a.last_ms > now_ms - c.last_ms;
            });
            deauths_.erase(oldest);
        }
        deauths_.push_back(Deauths{});
        d = &deauths_.back();
        d->bssid = b;
    }
    constexpr uint8_t kRing = sizeof(d->times) / sizeof(d->times[0]);
    if (d->n < kRing) {
        d->times[(d->head + d->n) % kRing] = now_ms;
        ++d->n;
    } else {
        d->times[d->head] = now_ms;
        d->head = static_cast<uint8_t>((d->head + 1) % kRing);
    }
    d->last_ms = now_ms;
    uint32_t count = 0;
    for (uint8_t i = 0; i < d->n; ++i)
        if (now_ms - d->times[(d->head + i) % kRing] <= kDeauthWindowMs) ++count;
    if (count < kDeauthThreshold || !allow(AlarmType::Deauth, b, now_ms)) return;
    const Network* n = find(b);
    raise(out, AlarmType::Deauth, n ? n->ssid : std::string(), b, channel, count, rssi, now_ms);
}

void Sentinella::on_beacon(const MgmtFrame& f, int8_t rssi, uint8_t channel, uint32_t now_ms, std::vector<Alarm>& out) {
    Bssid b;
    std::copy(f.bssid, f.bssid + 6, b.begin());
    Network* n = find(b);
    if (!n) {
        if (nets_.size() >= kMaxNetworks) {  // si dimentica la rete sentita meno di recente
            auto oldest = std::min_element(nets_.begin(), nets_.end(), [now_ms](const Network& a, const Network& c) {
                return now_ms - a.last_ms > now_ms - c.last_ms;
            });
            nets_.erase(oldest);
        }
        nets_.push_back(Network{});
        n = &nets_.back();
        n->bssid = b;
        n->channel = channel;
        n->rssi = rssi;
        n->channel_ms = now_ms;
        // Pioggia di beacon: BSSID mai sentiti prima (anche dopo che una rete è stata dimenticata per far posto).
        if (!seen_before(b) && static_cast<int32_t>(now_ms - learn_until_ms_) >= 0) {
            constexpr uint8_t kRing = sizeof(flood_times_) / sizeof(flood_times_[0]);
            if (flood_n_ < kRing) {
                flood_times_[(flood_head_ + flood_n_) % kRing] = now_ms;
                ++flood_n_;
            } else {
                flood_times_[flood_head_] = now_ms;
                flood_head_ = static_cast<uint8_t>((flood_head_ + 1) % kRing);
            }
            uint32_t count = 0;
            for (uint8_t i = 0; i < flood_n_; ++i)
                if (now_ms - flood_times_[(flood_head_ + i) % kRing] <= kFloodWindowMs) ++count;
            if (count >= kFloodThreshold && allow(AlarmType::BeaconFlood, Bssid{}, now_ms))
                raise(out, AlarmType::BeaconFlood, f.ssid, b, channel, count, rssi, now_ms);
        }
    } else if (channel == n->channel) {
        n->rssi = rssi;
        n->channel_ms = now_ms;
    } else if (rssi > n->rssi || elapsed_at_least(now_ms, n->channel_ms, kChannelStaleMs)) {
        // Sui 2,4 GHz un router si sente anche sui canali vicini, più debole: vale il canale dove si sente meglio.
        n->channel = channel;
        n->rssi = rssi;
        n->channel_ms = now_ms;
    }
    if (f.ssid[0] || n->ssid.empty()) n->ssid = f.ssid;  // una probe response può dare il nome di una rete nascosta
    if (f.auth != Auth::Unknown || n->auth == Auth::Unknown) n->auth = f.auth;
    ++n->frames;
    n->last_ms = now_ms;

    if (n->ssid.empty()) return;
    // Rete gemella: stesso nome, altro BSSID, sicurezza diversa. Suona per la più debole delle due.
    if (n->auth != Auth::Unknown) {
        for (const auto& o : nets_) {
            if (&o == n || o.ssid != n->ssid || o.auth == Auth::Unknown || o.auth == n->auth) continue;
            const Network& weak = level(n->auth) < level(o.auth) ? *n : o;
            if (!allow(AlarmType::Twin, weak.bssid, now_ms)) continue;
            raise(out, AlarmType::Twin, weak.ssid, weak.bssid, weak.channel, weak.frames, weak.rssi, now_ms);
            break;
        }
    }
    // Impostore: una delle mie reti da un BSSID che non è nel suo elenco.
    for (const auto& m : mine_) {
        if (m.ssid != n->ssid || m.bssids.empty()) continue;
        if (std::find(m.bssids.begin(), m.bssids.end(), b) == m.bssids.end() && allow(AlarmType::Impostor, b, now_ms))
            raise(out, AlarmType::Impostor, n->ssid, b, channel, n->frames, rssi, now_ms);
        break;
    }
}

std::vector<const Network*> Sentinella::networks_by_signal() const {
    std::vector<const Network*> v;
    v.reserve(nets_.size());
    for (const auto& n : nets_) v.push_back(&n);
    std::sort(v.begin(), v.end(), [](const Network* a, const Network* b) {
        if (a->rssi != b->rssi) return a->rssi > b->rssi;
        return a->bssid < b->bssid;  // ordine completo: stesso risultato su ogni compilatore
    });
    return v;
}

bool Sentinella::is_mine(const Network& n) const {
    for (const auto& m : mine_)
        if (m.ssid == n.ssid) return std::find(m.bssids.begin(), m.bssids.end(), n.bssid) != m.bssids.end();
    return false;
}

ChannelStats Sentinella::channel_stats(uint8_t channel) const {
    ChannelStats st;
    if (channel < 1 || channel > kChannels) return st;
    st.frames = channel_frames_[channel];
    for (const auto& n : nets_)
        if (n.channel == channel) ++st.networks;
    return st;
}

// ---------------- testo ----------------

std::string bssid_text(const Bssid& b) {
    char s[18];
    std::snprintf(s, sizeof s, "%02X:%02X:%02X:%02X:%02X:%02X", b[0], b[1], b[2], b[3], b[4], b[5]);
    return s;
}

bool parse_bssid(const std::string& s, Bssid& out) {
    if (s.size() != 17) return false;
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < 6; ++i) {
        const int hi = hex(s[i * 3]), lo = hex(s[i * 3 + 1]);
        if (hi < 0 || lo < 0 || (i < 5 && s[i * 3 + 2] != ':')) return false;
        out[i] = static_cast<uint8_t>(hi * 16 + lo);
    }
    return true;
}

// ---------------- Polpo Link (JSON) ----------------

void alarm_to_json(const Alarm& a, JsonObject o) {
    o["type"] = alarm_type_name(a.type);
    o["ssid"] = a.ssid;
    o["bssid"] = bssid_text(a.bssid);
    o["channel"] = a.channel;
    o["count"] = a.count;
    o["rssi"] = a.rssi;
    o["t_s"] = a.t_ms / 1000;
}

void state_to_json(const Sentinella* s, bool active, uint8_t channel, JsonDocument& d) {
    d["active"] = active;
    d["channel"] = channel;
    d["frames"] = s ? s->frames() : 0;
    JsonArray nets = d["networks"].to<JsonArray>();
    if (s) {
        size_t k = 0;
        for (const Network* n : s->networks_by_signal()) {
            if (k++ >= kStateNetworks) break;
            JsonObject o = nets.add<JsonObject>();
            o["ssid"] = n->ssid;
            o["bssid"] = bssid_text(n->bssid);
            o["channel"] = n->channel;
            o["auth"] = auth_name(n->auth);
            o["rssi"] = n->rssi;
            o["mine"] = s->is_mine(*n);
        }
    }
    JsonArray chans = d["channels"].to<JsonArray>();
    for (uint8_t c = 1; c <= kChannels; ++c) {
        const ChannelStats st = s ? s->channel_stats(c) : ChannelStats{};
        JsonObject o = chans.add<JsonObject>();
        o["channel"] = c;
        o["networks"] = st.networks;
        o["frames"] = st.frames;
    }
    JsonArray alarms = d["alarms"].to<JsonArray>();
    if (s)
        for (const Alarm& a : s->alarms()) alarm_to_json(a, alarms.add<JsonObject>());
}

void stats_to_json(const Sentinella& s, uint8_t channel, JsonDocument& d) {
    d["frames"] = s.frames();
    d["networks"] = s.networks().size();
    d["channel"] = channel;
}

bool mine_from_json(JsonVariantConst v, bool strict, std::vector<MyNetwork>& out, std::string& error) {
    out.clear();
    if (!v.is<JsonArrayConst>()) {
        error = "mine dev'essere un elenco di reti";
        return false;
    }
    JsonArrayConst arr = v.as<JsonArrayConst>();
    if (strict && arr.size() > kMaxMine) {
        error = "al massimo 8 reti in mine";
        return false;
    }
    for (JsonVariantConst e : arr) {
        MyNetwork m;
        m.ssid = e["ssid"] | "";
        JsonArrayConst list = e["bssids"].as<JsonArrayConst>();
        bool ok = !m.ssid.empty() && m.ssid.size() <= kMaxSsid && list.size() >= 1 && (!strict || list.size() <= kMaxMineBssids);
        for (JsonVariantConst x : list) {
            Bssid b;
            if (!x.is<const char*>() || !parse_bssid(x.as<const char*>(), b)) {
                if (strict) ok = false;
                continue;
            }
            if (m.bssids.size() < kMaxMineBssids && std::find(m.bssids.begin(), m.bssids.end(), b) == m.bssids.end())
                m.bssids.push_back(b);
        }
        if (m.bssids.empty()) ok = false;
        if (!ok) {
            if (strict) {
                error = "ogni rete di mine vuole un ssid di 1-32 byte e da 1 a 4 BSSID scritti come AA:BB:CC:DD:EE:FF";
                return false;
            }
            continue;
        }
        // lo stesso nome due volte: un'unica rete con i BSSID di entrambe (sempre al massimo 4)
        auto same = std::find_if(out.begin(), out.end(), [&m](const MyNetwork& x) { return x.ssid == m.ssid; });
        if (same != out.end()) {
            for (const auto& b : m.bssids)
                if (same->bssids.size() < kMaxMineBssids && std::find(same->bssids.begin(), same->bssids.end(), b) == same->bssids.end())
                    same->bssids.push_back(b);
        } else if (out.size() < kMaxMine) {
            out.push_back(std::move(m));
        }
    }
    return true;
}

bool mine_from_text(const std::string& text, std::vector<MyNetwork>& out) {
    JsonDocument doc;
    out.clear();
    if (deserializeJson(doc, text)) return false;
    std::string error;
    return mine_from_json(doc.as<JsonVariantConst>(), false, out, error);
}

std::string mine_to_text(const std::vector<MyNetwork>& mine) {
    // Una rete per riga, facile da leggere e da correggere a mano.
    if (mine.empty()) return "[]\n";
    std::string s = "[\n";
    for (size_t i = 0; i < mine.size(); ++i) {
        JsonDocument name;
        name.set(mine[i].ssid);
        std::string quoted;  // il nome tra virgolette, con i caratteri speciali protetti
        serializeJson(name, quoted);
        s += "  {\"ssid\": " + quoted + ", \"bssids\": [";
        for (size_t k = 0; k < mine[i].bssids.size(); ++k) s += (k ? ", \"" : "\"") + bssid_text(mine[i].bssids[k]) + "\"";
        s += i + 1 < mine.size() ? "]},\n" : "]}\n";
    }
    return s + "]\n";
}

// ---------------- registro ----------------

const char* const kAlarmCsvHeader = "t_s,tipo,ssid,bssid,canale,trame\n";

std::string alarm_csv(const Alarm& a) {
    // Il nome della rete lo sceglie chi la trasmette: tra virgolette, e mai come formula per un foglio di calcolo.
    std::string ssid = a.ssid;
    if (!ssid.empty() && (ssid[0] == '=' || ssid[0] == '+' || ssid[0] == '-' || ssid[0] == '@')) ssid = "'" + ssid;
    std::string quoted = "\"";
    for (char c : ssid) {
        if (c == '"') quoted += '"';
        quoted += c;
    }
    quoted += '"';
    char b[96];
    std::snprintf(b, sizeof b, "%u,%s,", static_cast<unsigned>(a.t_ms / 1000), alarm_type_name(a.type));
    std::string line = b;
    line += quoted;
    std::snprintf(b, sizeof b, ",%s,%u,%u\n", bssid_text(a.bssid).c_str(), static_cast<unsigned>(a.channel),
                  static_cast<unsigned>(a.count));
    return line + b;
}

}  // namespace wids
}  // namespace polpo
