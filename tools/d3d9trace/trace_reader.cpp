#include "trace_reader.h"

#include <algorithm>
#include <fcntl.h>
#include <snappy.h>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace d3dt {

static const Value kNull;

const Value& Value::operator[](size_t n) const {
    return (type == VT::Array || type == VT::Struct) && n < count ? items[n] : kNull;
}

const Value& Value::Member(const char* name) const {
    const Value& s = Deref();
    if (s.type != VT::Struct) return kNull;
    for (size_t n = 0; n < s.sig->members.size(); ++n)
        if (s.sig->members[n] == name) return s.items[n];
    return kNull;
}

const Value& Call::Arg(size_t n) const { return n < argCount ? args[n] : kNull; }

void* Arena::Alloc(size_t size) {
    size = (size + 15) & ~size_t(15);
    while (block_ < blocks_.size()) {
        if (used_ + size <= blocks_[block_].second) {
            void* p = blocks_[block_].first.get() + used_;
            used_ += size;
            return p;
        }
        ++block_;
        used_ = 0;
    }
    size_t cap = std::max<size_t>(size, 1 << 20);
    blocks_.emplace_back(std::unique_ptr<uint8_t[]>(new uint8_t[cap]), cap);
    used_ = size;
    return blocks_.back().first.get();
}

TraceReader::TraceReader(const std::string& path, unsigned threads) {
    fd_ = open(path.c_str(), O_RDONLY);
    struct stat st {};
    if (fd_ < 0 || fstat(fd_, &st) != 0) throw std::runtime_error("cannot open " + path);
    mapSize_ = size_t(st.st_size);
    void* m = mmap(nullptr, mapSize_, PROT_READ, MAP_PRIVATE, fd_, 0);
    if (m == MAP_FAILED) throw std::runtime_error("cannot map " + path);
    map_ = static_cast<const uint8_t*>(m);
    if (mapSize_ < 6 || map_[0] != 'a' || map_[1] != 't') throw std::runtime_error("not a Snappy apitrace file");
    for (size_t off = 2; off + 4 <= mapSize_;) {
        uint32_t len;
        memcpy(&len, map_ + off, 4);
        off += 4;
        if (len == 0) break;
        if (off + len > mapSize_) {
            endReason_ = "last chunk truncated";
            break;
        }
        chunks_.emplace_back(off, len);
        off += len;
    }
    if (!threads) threads = std::max(2u, std::thread::hardware_concurrency() / 2);
    slots_.resize(threads * 4);
    for (unsigned n = 0; n < threads; ++n) workers_.emplace_back([this] { Worker(); });

    try {
        uint64_t version = Uint();
        if (version != 6) throw std::runtime_error("unsupported trace version " + std::to_string(version));
        Uint(); // semantic version
        for (;;) {
            std::string name = Str();
            if (name.empty()) break;
            std::string value = Str();
            properties_.emplace_back(std::move(name), std::move(value));
        }
    } catch (const EndOfTrace&) {
        endReason_ = "file ends inside the header";
    }
}

TraceReader::~TraceReader() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) t.join();
    if (map_) munmap(const_cast<uint8_t*>(map_), mapSize_);
    if (fd_ >= 0) close(fd_);
}

void TraceReader::Worker() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        cv_.wait(lock, [this] { return stop_ || nextJob_ >= chunks_.size() || nextJob_ < chunk_ + slots_.size() - 1; });
        if (stop_ || nextJob_ >= chunks_.size()) return;
        size_t job = nextJob_++;
        lock.unlock();
        Slot& slot = slots_[job % slots_.size()];
        const char* src = reinterpret_cast<const char*>(map_ + chunks_[job].first);
        size_t size = 0;
        bool ok = snappy::GetUncompressedLength(src, chunks_[job].second, &size);
        if (ok) {
            if (slot.data.size() < size) slot.data.resize(size);
            ok = snappy::RawUncompress(src, chunks_[job].second, slot.data.data());
        }
        lock.lock();
        slot.size = size;
        slot.ok = ok;
        slot.chunk = int64_t(job);
        cv_.notify_all();
    }
}

bool TraceReader::NextChunk() {
    std::unique_lock<std::mutex> lock(mutex_);
    do {
        if (started_) ++chunk_;
        started_ = true;
        cv_.notify_all();
        if (chunk_ >= chunks_.size()) {
            if (endReason_.empty()) endReason_ = "end of file";
            return false;
        }
        Slot& slot = slots_[chunk_ % slots_.size()];
        cv_.wait(lock, [&] { return slot.chunk == int64_t(chunk_); });
        if (!slot.ok) {
            endReason_ = "corrupt chunk " + std::to_string(chunk_);
            return false;
        }
        pos_ = reinterpret_cast<const uint8_t*>(slot.data.data());
        end_ = pos_ + slot.size;
    } while (pos_ == end_);
    return true;
}

int64_t TraceReader::Sint() {
    uint8_t t = Byte();
    if (t == 3) return -int64_t(Uint());
    if (t == 4) return int64_t(Uint());
    throw std::runtime_error("bad signed integer in signature");
}

const uint8_t* TraceReader::Bytes(size_t n, Arena& arena) {
    uint8_t* out = static_cast<uint8_t*>(arena.Alloc(n + 1));
    size_t done = 0;
    while (done < n) {
        if (pos_ == end_ && !NextChunk()) throw EndOfTrace{};
        size_t take = std::min<size_t>(n - done, size_t(end_ - pos_));
        memcpy(out + done, pos_, take);
        pos_ += take;
        done += take;
    }
    out[n] = 0;
    return out;
}

std::string TraceReader::Str() {
    size_t n = Uint();
    std::string s;
    s.reserve(n);
    while (n--) s.push_back(char(Byte()));
    return s;
}

void TraceReader::ReadValue(Value& out, Arena& arena) {
    uint8_t t = Byte();
    switch (t) {
    case 0: out.type = VT::Null; break;
    case 1: out.type = VT::Bool; out.i = 0; break;
    case 2: out.type = VT::Bool; out.i = 1; break;
    case 3: out.type = VT::Int; out.i = -int64_t(Uint()); break;
    case 4: out.type = VT::Int; out.i = int64_t(Uint()); break;
    case 5: {
        uint8_t b[4];
        for (auto& x : b) x = Byte();
        float f;
        memcpy(&f, b, 4);
        out.type = VT::Float;
        out.f = f;
        break;
    }
    case 6: {
        uint8_t b[8];
        for (auto& x : b) x = Byte();
        out.type = VT::Float;
        memcpy(&out.f, b, 8);
        break;
    }
    case 7:
    case 8:
        out.type = t == 7 ? VT::String : VT::Blob;
        out.count = uint32_t(Uint());
        out.bytes = Bytes(out.count, arena);
        break;
    case 9: {
        size_t id = Uint();
        if (id >= enums_.size()) enums_.resize(id + 1);
        if (!enums_[id]) {
            for (size_t n = Uint(); n--;) {
                Str();
                Sint();
            }
            enums_[id] = true;
        }
        out.type = VT::Int;
        out.i = Sint();
        break;
    }
    case 10: {
        size_t id = Uint();
        if (id >= bitmasks_.size()) bitmasks_.resize(id + 1);
        if (!bitmasks_[id]) {
            for (size_t n = Uint(); n--;) {
                Str();
                Uint();
            }
            bitmasks_[id] = true;
        }
        out.type = VT::Int;
        out.i = int64_t(Uint());
        break;
    }
    case 11:
    case 12: {
        if (t == 11) {
            out.type = VT::Array;
            out.count = uint32_t(Uint());
        } else {
            size_t id = Uint();
            if (id >= structs_.size()) structs_.resize(id + 1);
            if (!structs_[id]) {
                auto s = std::make_unique<StructSig>();
                s->name = Str();
                s->members.resize(Uint());
                for (auto& m : s->members) m = Str();
                structs_[id] = std::move(s);
            }
            out.type = VT::Struct;
            out.sig = structs_[id].get();
            out.count = uint32_t(out.sig->members.size());
        }
        Value* items = static_cast<Value*>(arena.Alloc(sizeof(Value) * out.count));
        for (uint32_t n = 0; n < out.count; ++n) {
            new (&items[n]) Value;
            ReadValue(items[n], arena);
        }
        out.items = items;
        break;
    }
    case 13: out.type = VT::Pointer; out.i = int64_t(Uint()); break;
    case 14: {
        // human readable + machine value: keep both as a two element array
        out.type = VT::Array;
        out.count = 2;
        Value* items = static_cast<Value*>(arena.Alloc(sizeof(Value) * 2));
        for (int n = 0; n < 2; ++n) {
            new (&items[n]) Value;
            ReadValue(items[n], arena);
        }
        out.items = items;
        break;
    }
    case 15:
        out.type = VT::WString;
        for (size_t n = Uint(); n--;) Uint();
        break;
    default: throw std::runtime_error("unknown value type " + std::to_string(t));
    }
}

void TraceReader::ReadDetails(Call& call, Arena& arena) {
    for (;;) {
        uint8_t c = Byte();
        switch (c) {
        case 0: return;
        case 1: {
            size_t index = Uint();
            if (index >= 16) throw std::runtime_error("too many arguments");
            while (call.argCount <= index) call.args[call.argCount++] = Value();
            ReadValue(call.args[index], arena);
            break;
        }
        case 2:
            ReadValue(call.ret, arena);
            call.hasRet = true;
            break;
        case 4:
            for (size_t n = Uint(); n--;) {
                size_t id = Uint();
                if (id >= frames_.size()) frames_.resize(id + 1);
                if (frames_[id]) continue;
                frames_[id] = true;
                while (uint8_t d = Byte()) {
                    if (d <= 3) Str();
                    else Uint();
                }
            }
            break;
        case 5: Uint(); break;
        default: throw std::runtime_error("unknown call detail " + std::to_string(c));
        }
    }
}

TraceReader::Event TraceReader::Next(Call& call, Arena& arena) {
    call.argCount = 0;
    call.hasRet = false;
    call.ret = Value();
    call.sig = nullptr;
    try {
        uint8_t e = Byte();
        if (e == 0) {
            Uint(); // thread
            size_t id = Uint();
            if (id >= functions_.size()) functions_.resize(id + 1);
            if (!functions_[id]) {
                auto s = std::make_unique<FunctionSig>();
                s->name = Str();
                s->args.resize(Uint());
                for (auto& a : s->args) a = Str();
                functions_[id] = std::move(s);
            }
            call.sig = functions_[id].get();
            call.no = nextCall_++;
            ReadDetails(call, arena);
            return Event::Enter;
        }
        if (e == 1) {
            call.no = Uint();
            ReadDetails(call, arena);
            return Event::Leave;
        }
        throw std::runtime_error("unknown event " + std::to_string(e) + " after call " + std::to_string(nextCall_));
    } catch (const EndOfTrace&) {
        return Event::End;
    }
}

} // namespace d3dt
