#include "manager/core/tae_merge.h"

#include <algorithm>
#include <cstring>
#include <map>

namespace {

using mdl::Bytes;
using mdl::View;

constexpr size_t k_file_head = 0xb0, k_list_entry = 16, k_move_head = 48, k_event = 24, k_group = 32;
constexpr int32_t k_max_moves = 100000;

template <class T> bool get(View in, uint64_t off, T& out)
{
    if (off > in.size() || in.size() - off < sizeof(T)) {
        return false;
    }
    std::memcpy(&out, in.data() + off, sizeof(T));
    return true;
}

template <class T> void put(Bytes& b, size_t off, T v)
{
    std::memcpy(b.data() + off, &v, sizeof(v));
}

template <class T> void add(Bytes& b, T v)
{
    const auto* p = (const uint8_t*)&v;
    b.insert(b.end(), p, p + sizeof(v));
}

void align(Bytes& b, size_t phase = 0) // to 16 bytes, or as far past such a place as phase is
{
    b.resize(b.size() + (16 + phase % 16 - b.size() % 16) % 16);
}

// One move: a head with the places and numbers of its parts, and one block with all of them: its animation, the moments, the events that
// start and end at them, what each event does, and the groups of events.
struct Move {
    int64_t id = 0;
    size_t head = 0, from = 0, to = 0; // the block is [from, to)
};
struct Table {
    View data;
    size_t list = 0; // where the list of moves starts; before it only the table's own head and names
    std::vector<Move> moves; // ids ascending
};

// A move taken apart, for comparing: tools leave different gaps between the parts.
struct Parts {
    Bytes meaning;
    std::vector<std::pair<size_t, uint8_t>> pointers; // every place in the move that names another one, and its size
};

std::optional<Parts> read_move(View d, const Move& m)
{
    Parts out;
    const auto inside = [&](int64_t at, uint64_t size) { return at >= (int64_t)m.from && (uint64_t)at <= m.to && size <= m.to - (uint64_t)at; };
    const auto pointer = [&](uint64_t place) { out.pointers.push_back({ (size_t)place, (uint8_t)8 }); };
    int64_t events = 0, groups = 0, times = 0, file = 0;
    int32_t event_count = 0, group_count = 0, time_count = 0, rest = 0;
    if (!get(d, m.head, events) || !get(d, m.head + 8, groups) || !get(d, m.head + 16, times) || !get(d, m.head + 24, file) || !get(d, m.head + 32, event_count)
        || !get(d, m.head + 36, group_count) || !get(d, m.head + 40, time_count) || !get(d, m.head + 44, rest) || event_count < 0 || group_count < 0 || time_count < 0 || rest) {
        return std::nullopt;
    }
    if ((event_count && !inside(events, (uint64_t)event_count * k_event)) || (group_count && !inside(groups, (uint64_t)group_count * k_group))
        || (time_count && !inside(times, (uint64_t)time_count * 4)) || !inside(file, 48)) {
        return std::nullopt;
    }
    const int64_t parts[] = { events, groups, times, file };
    for (size_t i = 0; i < 4; ++i) { // a part that is empty may still say where it would be
        if (parts[i]) {
            if (!inside(parts[i], 0)) {
                return std::nullopt;
            }
            pointer(m.head + i * 8);
        }
    }
    // Where the parts start that are not empty: a name and what an event does have no length, they go on until the next part.
    std::vector<int64_t> starts { (int64_t)m.to, file };
    for (const auto& [at, count] : { std::pair(events, event_count), std::pair(groups, group_count), std::pair(times, time_count) }) {
        if (count) {
            starts.push_back(at);
        }
    }
    std::sort(starts.begin(), starts.end());
    // The animation: kind 0 has a file of its own, kind 1 uses another move's.
    int64_t kind = 0, body = 0, name = 0, source = 0;
    get(d, file, kind);
    get(d, file + 8, body);
    if (kind < 0 || kind > 1 || !inside(body, 32) || !get(d, body, name) || !get(d, body + 8, source)) {
        return std::nullopt;
    }
    pointer(file + 8);
    add(out.meaning, kind);
    add(out.meaning, source);
    out.meaning.insert(out.meaning.end(), d.begin() + body + 16, d.begin() + body + 32);
    char16_t c = 0;
    if (name) {
        if (!inside(name, 0)) {
            return std::nullopt;
        }
        pointer(body);
        const int64_t stop = *std::lower_bound(starts.begin(), starts.end(), name); // the name itself: there is none
        for (; name != stop; name += 2) {
            if (stop - name < 2 || !get(d, name, c)) {
                return std::nullopt;
            }
            if (!c) {
                break;
            }
            add(out.meaning, c);
        }
        if (c) {
            return std::nullopt;
        }
    }
    add(out.meaning, c);
    for (int32_t i = 0; i < event_count; ++i) {
        int64_t what = 0;
        get(d, events + i * k_event + 16, what);
        starts.push_back(what);
    }
    std::sort(starts.begin(), starts.end());
    for (int32_t i = 0; i < event_count; ++i) {
        const uint64_t e = events + i * k_event;
        int64_t start = 0, end = 0, what = 0, type = 0, values = 0;
        get(d, e, start);
        get(d, e + 8, end);
        get(d, e + 16, what);
        for (const int64_t t : { start, end }) {
            uint32_t time = 0;
            if (t < times || (t - times) % 4 || (t - times) / 4 >= time_count || !get(d, t, time)) {
                return std::nullopt;
            }
            add(out.meaning, time);
        }
        if (!inside(what, 16) || !get(d, what, type) || !get(d, what + 8, values)) {
            return std::nullopt;
        }
        pointer(e);
        pointer(e + 8);
        pointer(e + 16);
        add(out.meaning, type);
        if (values) {
            const int64_t stop = *std::upper_bound(starts.begin(), starts.end(), what);
            if (values != what + 16 || values > stop) {
                return std::nullopt;
            }
            pointer(what + 8);
            size_t size = (size_t)(stop - values);
            while (size && !d[values + size - 1]) { // zeros at the end may be the gap to the next part
                --size;
            }
            add(out.meaning, (uint32_t)size);
            out.meaning.insert(out.meaning.end(), d.begin() + values, d.begin() + values + size);
        }
    }
    for (int32_t i = 0; i < group_count; ++i) {
        const uint64_t g = groups + i * k_group;
        int64_t count = 0, members = 0, about = 0, type = 0, more = 0;
        get(d, g, count);
        get(d, g + 8, members);
        get(d, g + 16, about);
        if (count < 0 || count > event_count || (count && !inside(members, (uint64_t)count * 4)) || !inside(about, 16) || !get(d, about, type) || !get(d, about + 8, more) || more) {
            return std::nullopt;
        }
        if (members) {
            if (!inside(members, 0)) {
                return std::nullopt;
            }
            pointer(g + 8);
        }
        pointer(g + 16);
        add(out.meaning, type);
        add(out.meaning, count);
        for (int64_t k = 0; k < count; ++k) {
            int32_t event = 0;
            get(d, members + k * 4, event);
            if (event < events || (event - events) % (int64_t)k_event || (event - events) / (int64_t)k_event >= event_count) {
                return std::nullopt;
            }
            out.pointers.push_back({ (size_t)(members + k * 4), (uint8_t)4 });
            add(out.meaning, (int32_t)((event - events) / (int64_t)k_event));
        }
    }
    std::sort(out.pointers.begin(), out.pointers.end()); // two events may share what they do: each place once
    out.pointers.erase(std::unique(out.pointers.begin(), out.pointers.end()), out.pointers.end());
    return out;
}

std::optional<Table> open(View d)
{
    int32_t size = 0, count = 0;
    int64_t list = 0, groups = 0, first = 0;
    if (!is_tae(d) || d.size() < k_file_head || !get(d, 0x0c, size) || (uint32_t)size != d.size() || !get(d, 0x54, count) || !get(d, 0x58, list) || !get(d, 0x60, groups)
        || !get(d, 0x78, first) || count < 1 || count > k_max_moves || list < (int64_t)k_file_head || groups < list || first < list) {
        return std::nullopt;
    }
    Table out { d, (size_t)list, {} };
    for (int32_t i = 0; i < count; ++i) {
        int64_t id = 0, head = 0, file = 0;
        if (!get(d, (uint64_t)list + i * k_list_entry, id) || !get(d, (uint64_t)list + i * k_list_entry + 8, head) || head < list || !get(d, (uint64_t)head + 24, file)
            || file < head + (int64_t)k_move_head || (uint64_t)file >= d.size() || (i && (id <= out.moves.back().id || (uint64_t)file <= out.moves.back().from))) {
            return std::nullopt;
        }
        if (i) {
            out.moves.back().to = (size_t)file;
        }
        out.moves.push_back({ id, (size_t)head, (size_t)file, d.size() });
    }
    if (out.moves.front().id < INT32_MIN || out.moves.back().id > INT32_MAX) {
        return std::nullopt; // the list of runs has room for 32 bits
    }
    return out;
}

struct Chosen {
    const Table* table;
    const Move* move;
    const Parts* parts;
};

Bytes write(const Table& ours, const std::vector<Chosen>& moves)
{
    Bytes out(ours.data.begin(), ours.data.begin() + ours.list);
    const size_t list = out.size(), groups = list + moves.size() * k_list_entry;
    std::vector<std::pair<size_t, size_t>> runs; // of ids without a gap
    for (size_t i = 0; i < moves.size(); ++i) {
        if (runs.empty() || moves[i].move->id != moves[i - 1].move->id + 1) {
            runs.push_back({ i, i });
        }
        runs.back().second = i;
    }
    out.resize(groups);
    add(out, (int64_t)runs.size());
    add(out, (int64_t)(groups + 16));
    for (const auto& [first, last] : runs) {
        add(out, (int32_t)moves[first].move->id);
        add(out, (int32_t)moves[last].move->id);
        add(out, (int64_t)(list + first * k_list_entry));
    }
    align(out);
    const size_t heads = out.size();
    out.resize(heads + moves.size() * k_move_head);
    for (size_t i = 0; i < moves.size(); ++i) {
        const auto& [table, move, parts] = moves[i];
        align(out, move->from);
        const size_t head = heads + i * k_move_head, from = out.size();
        put(out, list + i * k_list_entry, move->id);
        put(out, list + i * k_list_entry + 8, (int64_t)head);
        std::memcpy(out.data() + head, table->data.data() + move->head, k_move_head);
        out.insert(out.end(), table->data.begin() + move->from, table->data.begin() + move->to);
        const int64_t shift = (int64_t)from - (int64_t)move->from;
        for (const auto& [place, bytes] : parts->pointers) {
            const size_t now = place >= move->from && place < move->to ? place - move->from + from : place - move->head + head;
            if (bytes == 8) {
                int64_t v = 0;
                std::memcpy(&v, out.data() + now, sizeof(v));
                put(out, now, v + shift);
            } else {
                int32_t v = 0;
                std::memcpy(&v, out.data() + now, sizeof(v));
                put(out, now, (int32_t)(v + shift));
            }
        }
    }
    put(out, 0x0c, (int32_t)out.size());
    put(out, 0x54, (int32_t)moves.size());
    put(out, 0x60, (int64_t)groups);
    put(out, 0x70, (int64_t)moves.size());
    put(out, 0x78, (int64_t)heads);
    return out;
}

// id -> the move taken apart; nullopt when one of them cannot be read.
std::optional<std::map<int64_t, Parts>> read_all(const Table& t)
{
    std::map<int64_t, Parts> out;
    for (const Move& m : t.moves) {
        auto parts = read_move(t.data, m);
        if (!parts) {
            return std::nullopt;
        }
        out.emplace_hint(out.end(), m.id, std::move(*parts));
    }
    return out;
}

} // namespace

bool is_tae(mdl::View data)
{
    static constexpr uint8_t start[] = { 'T', 'A', 'E', ' ', 0, 0, 0, 0xff, 0x0d, 0, 1, 0 }; // 64-bit places, Elden Ring's version
    return data.size() >= sizeof(start) && std::memcmp(data.data(), start, sizeof(start)) == 0;
}

std::optional<TaeMerge> merge_tae(mdl::View game, mdl::View ours, mdl::View theirs)
{
    const auto g = open(game), o = open(ours), t = open(theirs);
    if (!g || !o || !t) {
        return std::nullopt;
    }
    const auto game_moves = read_all(*g), our_moves = read_all(*o), their_moves = read_all(*t);
    if (!game_moves || !our_moves || !their_moves) {
        return std::nullopt;
    }
    std::map<int64_t, Chosen> chosen;
    for (const Move& m : o->moves) {
        chosen[m.id] = { &*o, &m, &our_moves->at(m.id) };
    }
    TaeMerge out;
    const auto as_in_game = [&](int64_t id, const Parts& p) {
        const auto it = game_moves->find(id);
        return it != game_moves->end() && it->second.meaning == p.meaning;
    };
    for (const Move& m : t->moves) {
        const Parts& p = their_moves->at(m.id);
        if (as_in_game(m.id, p)) {
            continue;
        }
        const auto it = chosen.find(m.id);
        if (it != chosen.end() && it->second.parts->meaning == p.meaning) {
            continue;
        }
        if (it != chosen.end() && !as_in_game(m.id, *it->second.parts)) {
            out.clashes.push_back(m.id);
            continue;
        }
        chosen[m.id] = { &*t, &m, &p };
        out.taken.push_back(m.id);
    }
    std::vector<Chosen> moves;
    for (const auto& [id, c] : chosen) {
        moves.push_back(c);
    }
    out.data = write(*o, moves);
    if (out.data.size() > INT32_MAX) {
        return std::nullopt;
    }
    return out;
}

std::optional<mdl::Bytes> rewrite_tae(mdl::View data)
{
    const auto t = open(data);
    const auto parts = t ? read_all(*t) : std::nullopt;
    if (!parts) {
        return std::nullopt;
    }
    std::vector<Chosen> moves;
    for (const Move& m : t->moves) {
        moves.push_back({ &*t, &m, &parts->at(m.id) });
    }
    return write(*t, moves);
}
