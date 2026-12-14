// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Kerem Kilic (Ellic Studio)
// What a MIDI FX has sounding (midi_fx.h).
#include "midi_fx.h"

namespace {
// Whether an end is of that note: -1 in either's id, and in the end's port, channel and key, is any.
bool ends(const Event& off, const Event& on) {
    return (off.port < 0 || off.port == on.port) && (off.channel < 0 || off.channel == on.channel) && (off.key < 0 || off.key == on.key)
        && (off.id < 0 || on.id < 0 || off.id == on.id);
}
} // namespace

void Notes::pass(Out& out, const Event& event) {
    using Kind = Event::Kind;
    const bool off = event.kind == Kind::Off || event.kind == Kind::Choke;
    for (unsigned n = count; n-- > 0;) {
        auto& note = notes[n];
        if (event.kind == Kind::On) { // it has the key from here on; the same note again is still one, with one end
            if (!note.on(event, event.key)) continue;
            if (note.own) end(out, event.at, n);
            else if (note.from.id == event.id) notes[n] = notes[--count];
        } else if (off && note.own) {
            if (note.from.kind == Kind::On && ends(event, note.from)) end(out, event.at, n);
        } else if (event.kind == Kind::AllOff && note.from.channel == event.channel) {
            end(out, event.at, n);
        }
    }
    const bool sent = out.send(event);
    if (event.kind == Kind::On && sent && count < notes.size()) notes[count++] = {event, event.key, false, false};
    if (!off) return;
    for (unsigned n = count; n-- > 0;) {
        if (notes[n].own || !ends(event, notes[n].from)) continue;
        if (sent) notes[n] = notes[--count];
        else notes[n].owed = true;
    }
}

bool Notes::start(Out& out, uint32_t at, const Event& from, int key, double velocity) {
    if (key < 0 || key > 127 || velocity <= 0) return false;
    for (unsigned n = count; n-- > 0;) {
        if (!notes[n].on(from, key)) continue;
        if (!notes[n].own) return false;
        end(out, at, n);
    }
    if (count == notes.size()) return false; // no room to remember it: it would never end
    Event on = from;
    on.at = at; on.kind = Event::Kind::On; on.key = int16_t(key); on.id = -1; on.velocity = velocity; on.raw = nullptr;
    if (!out.send(on)) return false;
    notes[count++] = {from, int16_t(key), true, false};
    return true;
}

std::array<uint64_t, 4> Notes::keys() const {
    std::array<uint64_t, 4> bits {};
    for (unsigned n = 0; n < count; ++n) bits[(notes[n].own ? 2 : 0) + notes[n].key / 64] |= uint64_t(1) << (notes[n].key % 64);
    return bits;
}
