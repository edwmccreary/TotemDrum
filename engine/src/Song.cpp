#include "totem/engine/Song.h"

#include <algorithm>

namespace totem {

namespace {
auto lowerBound(std::vector<Point>& points, std::int64_t tick) {
    return std::lower_bound(points.begin(), points.end(), tick, [](const Point& p, std::int64_t t) { return p.tick < t; });
}
auto lowerBound(const std::vector<Point>& points, std::int64_t tick) {
    return std::lower_bound(points.begin(), points.end(), tick, [](const Point& p, std::int64_t t) { return p.tick < t; });
}
} // namespace

void Channel::set(std::int64_t tick, float value) {
    auto it = lowerBound(points, tick);
    if (it != points.end() && it->tick == tick)
        it->value = value;
    else
        points.insert(it, Point{tick, value});
}

void Channel::erase(std::int64_t tick) {
    auto it = lowerBound(points, tick);
    if (it != points.end() && it->tick == tick)
        points.erase(it);
}

void Channel::eraseRange(std::int64_t first, std::int64_t last) {
    if (last < first)
        return;
    points.erase(lowerBound(points, first), lowerBound(points, last + 1));
}

const Point* Channel::at(std::int64_t tick) const {
    auto it = lowerBound(points, tick);
    return it != points.end() && it->tick == tick ? &*it : nullptr;
}

float Channel::valueAt(std::int64_t tick) const {
    auto it = lowerBound(points, tick + 1); // first point after tick
    return it == points.begin() ? 0.0f : std::prev(it)->value;
}

Channel* Track::find(ChannelKind kind, int control) {
    for (auto& c : channels)
        if (c.kind == kind && (kind != ChannelKind::Control || c.control == control))
            return &c;
    return nullptr;
}

const Channel* Track::find(ChannelKind kind, int control) const { return const_cast<Track*>(this)->find(kind, control); }

Channel* Track::find(int laneIndex, ChannelKind kind, int control) {
    for (auto& c : channels)
        if (laneOf(c) == laneIndex && c.kind == kind && (kind != ChannelKind::Control || c.control == control))
            return &c;
    return nullptr;
}

const Channel* Track::find(int laneIndex, ChannelKind kind, int control) const {
    return const_cast<Track*>(this)->find(laneIndex, kind, control);
}

Track* Sequence::findTrack(int instrument, int lane) {
    for (auto& t : tracks)
        if (t.instrument == instrument && t.lane == lane)
            return &t;
    return nullptr;
}

const Track* Sequence::findTrack(int instrument, int lane) const {
    return const_cast<Sequence*>(this)->findTrack(instrument, lane);
}

Sequence* Song::findSequence(std::uint32_t id) {
    for (auto& s : sequences)
        if (s.id == id)
            return &s;
    return nullptr;
}

const Sequence* Song::findSequence(std::uint32_t id) const { return const_cast<Song*>(this)->findSequence(id); }

Sequence& Song::addSequence(std::string name) {
    Sequence& s = sequences.emplace_back();
    s.id = newId();
    s.name = std::move(name);
    return s;
}

Track& Song::laneTrack(Sequence& seq, int instrument, int lane) {
    if (Track* t = seq.findTrack(instrument, lane))
        return *t;
    Track& t = seq.tracks.emplace_back();
    t.id = newId();
    t.instrument = instrument;
    t.lane = lane;
    for (ChannelKind kind : {ChannelKind::Gate, ChannelKind::Pitch, ChannelKind::Velocity, ChannelKind::Pressure}) {
        Channel& c = t.channels.emplace_back();
        c.id = newId();
        c.lane = lane;
        c.kind = kind;
    }
    return t;
}

Song Song::makeDefault() {
    Song song;
    Sequence& s = song.addSequence("Sequence 1");
    song.recordSequenceId = s.id;
    return song;
}

} // namespace totem
