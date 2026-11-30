#include "polpo/link/canali.h"

#include <algorithm>
#include <cstdio>

namespace polpo {
namespace link {

const char* channel_name(Channel c) {
    switch (c) {
        case Channel::Usb: return "usb";
        case Channel::Ble: return "ble";
        default: return "";
    }
}

// ---------------- sessione ----------------

std::string Session::preprocess(const std::string& line, Channel from, bool busy, Request& out) const {
    const bool mine = owned_by(from);
    std::string pre = link::preprocess(line, mine, busy, out);
    if (!pre.empty()) return pre;
    if (out.cmd == "hello" && active() && !mine)
        return make_error(out.id, "busy",
                          owner_ == Channel::Ble ? "il Polpo è già collegato via Bluetooth" : "il Polpo è già collegato via USB");
    return std::string();
}

bool Session::channel_lost(Channel c) {
    if (!owned_by(c)) return false;
    owner_ = Channel::None;
    return true;
}

// ---------------- finestra di abbinamento ----------------

void PairingWindow::open(uint32_t now) {
    state_ = State::Waiting;
    deadline_ = now + kOpenMs;
    code_ = 0;
}

void PairingWindow::close() {
    state_ = State::Closed;
    code_ = 0;
}

void PairingWindow::tick(uint32_t now) {
    if (open_state() && static_cast<int32_t>(deadline_ - now) <= 0) {
        state_ = State::Expired;
        code_ = 0;
    }
}

bool PairingWindow::accepts(uint32_t now) const { return open_state() && static_cast<int32_t>(deadline_ - now) > 0; }

void PairingWindow::code_shown(uint32_t code, uint32_t now) {
    if (!accepts(now)) return;
    state_ = State::Code;
    code_ = code;
    if (static_cast<int32_t>(deadline_ - (now + kCodeMs)) < 0) deadline_ = now + kCodeMs;
}

void PairingWindow::finished(bool ok, uint32_t now) {
    if (!open_state()) return;
    code_ = 0;
    if (ok) {
        state_ = State::Paired;
    } else {
        state_ = State::Failed;
        tick(now);
    }
}

uint32_t PairingWindow::seconds_left(uint32_t now) const {
    if (!accepts(now)) return 0;
    return (deadline_ - now + 999) / 1000;
}

std::string format_passkey(uint32_t code) {
    char b[12];
    std::snprintf(b, sizeof b, "%06u", static_cast<unsigned>(code % 1000000));
    return b;
}

bool keep_unsecured(uint32_t connected_at, uint32_t now, bool pairing_open) {
    return pairing_open || now - connected_at < kUnsecuredGraceMs;
}

size_t chunk_size(uint16_t mtu) { return static_cast<size_t>(mtu < kMinMtu ? kMinMtu : mtu) - 3; }

// ---------------- coda delle notifiche ----------------

bool ChunkQueue::push_line(const std::string& line) {
    if (size() + line.size() + 1 > limit_) return false;
    if (head_ > 0 && head_ >= buf_.size() / 2) {  // si recupera lo spazio già spedito
        buf_.erase(0, head_);
        head_ = 0;
    }
    buf_ += line;
    buf_.push_back('\n');
    return true;
}

size_t ChunkQueue::peek(uint16_t mtu, const uint8_t** data) const {
    const size_t n = std::min(size(), chunk_size(mtu));
    *data = reinterpret_cast<const uint8_t*>(buf_.data()) + head_;
    return n;
}

void ChunkQueue::pop(size_t n) {
    head_ += std::min(n, size());
    if (head_ == buf_.size()) clear();
}

void ChunkQueue::clear() {
    buf_.clear();
    head_ = 0;
}

}  // namespace link
}  // namespace polpo
