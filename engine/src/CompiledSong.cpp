#include "totem/engine/CompiledSong.h"

#include <algorithm>
#include <map>
#include <tuple>

namespace totem {

namespace {

bool isContinuous(ChannelKind k) { return k != ChannelKind::Gate && k != ChannelKind::Pitch; }

using LaneKey = std::tuple<std::uint32_t, std::uint32_t, int>;      // seq id, track id, lane
using MixKey = std::tuple<int, int>;                                 // instrument, lane
using SlotKey = std::tuple<int, int, ChannelKind, int>;              // instrument, lane, kind, control

template <typename Map, typename Key>
int lookup(const Map& map, const Key& key) {
    auto it = map.find(key);
    return it == map.end() ? -1 : it->second;
}

} // namespace

std::unique_ptr<CompiledSong> compileSong(const Song& song, const CompiledSong* previous) {
    auto out = std::make_unique<CompiledSong>();
    CompiledSong& c = *out;

    // Index the previous build by stable keys so playback state can be carried over.
    std::map<std::uint32_t, int> prevSeq, prevChan;
    std::map<LaneKey, int> prevLane;
    std::map<MixKey, int> prevMix;
    std::map<SlotKey, int> prevSlot;
    if (previous != nullptr) {
        for (int i = 0; i < static_cast<int>(previous->sequences.size()); ++i)
            prevSeq[previous->sequences[i].id] = i;
        for (int i = 0; i < static_cast<int>(previous->channels.size()); ++i)
            prevChan[previous->channels[i].id] = i;
        for (int i = 0; i < static_cast<int>(previous->laneSources.size()); ++i) {
            const auto& l = previous->laneSources[i];
            prevLane[{l.seqId, l.trackId, l.lane}] = i;
        }
        for (int i = 0; i < static_cast<int>(previous->mixLanes.size()); ++i)
            prevMix[{previous->mixLanes[i].instrument, previous->mixLanes[i].lane}] = i;
        for (int i = 0; i < static_cast<int>(previous->slots.size()); ++i) {
            const auto& s = previous->slots[i];
            prevSlot[{s.instrument, s.lane, s.kind, s.control}] = i;
        }
    }

    std::map<LaneKey, int> laneIndex;
    std::map<MixKey, int> mixIndex;
    std::map<SlotKey, int> slotIndex;
    std::vector<std::vector<int>> slotChannels;
    std::vector<int> mixSources; // lane sources per mix lane

    for (const Sequence& seq : song.sequences) {
        const int si = static_cast<int>(c.sequences.size());
        CompiledSong::Seq& cs = c.sequences.emplace_back();
        cs.id = seq.id;
        cs.length = std::max<std::int64_t>(1, seq.length);
        cs.loopStart = std::clamp<std::int64_t>(seq.loopStart, 0, cs.length - 1);
        cs.loopEnd = std::clamp<std::int64_t>(seq.loopEnd, cs.loopStart + 1, cs.length);
        cs.reverse = seq.direction == PlayDirection::Reverse;
        cs.speed = std::clamp(seq.speed, kMinSequenceSpeed, kMaxSequenceSpeed);
        cs.active = seq.active;
        cs.firstChannel = static_cast<int>(c.channels.size());
        cs.prev = lookup(prevSeq, seq.id);
        if (seq.id == song.recordSequenceId)
            c.recordSequence = si;

        for (const Track& track : seq.tracks) {
            for (const Channel& ch : track.channels) {
                const int lane = track.laneOf(ch);
                const int ci = static_cast<int>(c.channels.size());
                CompiledSong::Chan& cc = c.channels.emplace_back();
                cc.id = ch.id;
                cc.seq = si;
                cc.kind = ch.kind;
                cc.control = ch.control;
                cc.points = ch.points;
                cc.prev = lookup(prevChan, ch.id);

                const MixKey mixKey{track.instrument, lane};
                int mi = lookup(mixIndex, mixKey);
                if (mi < 0) {
                    mi = static_cast<int>(c.mixLanes.size());
                    mixIndex[mixKey] = mi;
                    CompiledSong::MixLane& ml = c.mixLanes.emplace_back();
                    ml.instrument = track.instrument;
                    ml.lane = lane;
                    ml.prev = lookup(prevMix, mixKey);
                    mixSources.push_back(0);
                }

                if (isContinuous(ch.kind)) {
                    const SlotKey key{track.instrument, lane, ch.kind, ch.kind == ChannelKind::Control ? ch.control : 0};
                    int slot = lookup(slotIndex, key);
                    if (slot < 0) {
                        slot = static_cast<int>(c.slots.size());
                        slotIndex[key] = slot;
                        CompiledSong::Slot& s = c.slots.emplace_back();
                        s.instrument = track.instrument;
                        s.lane = lane;
                        s.kind = ch.kind;
                        s.control = std::get<3>(key);
                        s.prev = lookup(prevSlot, key);
                        slotChannels.emplace_back();
                        if (ch.kind == ChannelKind::Velocity)
                            c.mixLanes[mi].velocitySlot = slot;
                    }
                    cc.slot = slot;
                    slotChannels[slot].push_back(ci);
                    continue;
                }

                // Gate or Pitch: part of this track's lane source.
                const LaneKey laneKey{seq.id, track.id, lane};
                int li = lookup(laneIndex, laneKey);
                if (li < 0) {
                    li = static_cast<int>(c.laneSources.size());
                    laneIndex[laneKey] = li;
                    CompiledSong::LaneSource& ls = c.laneSources.emplace_back();
                    ls.seq = si;
                    ls.seqId = seq.id;
                    ls.trackId = track.id;
                    ls.instrument = track.instrument;
                    ls.lane = lane;
                    ls.mixLane = mi;
                    ls.prev = lookup(prevLane, laneKey);
                    ++mixSources[mi];
                }
                cc.laneSource = li;
                if (ch.kind == ChannelKind::Gate && c.laneSources[li].gate < 0)
                    c.laneSources[li].gate = ci;
                if (ch.kind == ChannelKind::Pitch && c.laneSources[li].pitch < 0)
                    c.laneSources[li].pitch = ci;
            }
        }
        cs.channelCount = static_cast<int>(c.channels.size()) - cs.firstChannel;
    }

    // A note table per mix lane, big enough for every source to hold a different pitch.
    for (std::size_t mi = 0; mi < c.mixLanes.size(); ++mi) {
        c.mixLanes[mi].firstNote = static_cast<int>(c.notes.size());
        c.mixLanes[mi].noteCapacity = std::max(1, mixSources[mi]);
        c.notes.resize(c.notes.size() + static_cast<std::size_t>(c.mixLanes[mi].noteCapacity));
    }

    for (std::size_t s = 0; s < c.slots.size(); ++s) {
        c.slots[s].firstContributor = static_cast<int>(c.contributors.size());
        c.slots[s].contributorCount = static_cast<int>(slotChannels[s].size());
        c.contributors.insert(c.contributors.end(), slotChannels[s].begin(), slotChannels[s].end());
    }

    return out;
}

} // namespace totem
