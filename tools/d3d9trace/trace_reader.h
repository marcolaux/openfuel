// Streaming reader for apitrace containers (format version 6, Snappy chunks).
// Format: https://github.com/apitrace/apitrace/blob/master/docs/FORMAT.markdown
#pragma once
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace d3dt {

enum class VT : uint8_t { Null, Bool, Int, Float, String, Blob, Array, Struct, Pointer, WString };

struct StructSig {
    std::string name;
    std::vector<std::string> members;
};

struct Value {
    VT type = VT::Null;
    uint32_t count = 0; // string/blob bytes, array/struct elements
    union {
        int64_t i;
        double f;
        const uint8_t* bytes;
        const Value* items;
    };
    const StructSig* sig = nullptr;
    Value() : i(0) {}

    int64_t Int() const { return type == VT::Float ? int64_t(f) : (type == VT::Int || type == VT::Bool || type == VT::Pointer) ? i : 0; }
    uint32_t U32() const { return uint32_t(Int()); }
    uint64_t Ptr() const { return uint64_t(Int()); }
    float Flt() const { return type == VT::Float ? float(f) : float(Int()); }
    bool IsNull() const { return type == VT::Null; }
    // apitrace writes "pointer to X" as an array with one element.
    const Value& Deref() const { return type == VT::Array && count ? items[0] : *this; }
    const Value& operator[](size_t n) const;
    const Value& Member(const char* name) const;
};

struct FunctionSig {
    std::string name;
    std::vector<std::string> args;
    int handler = -1; // filled in by the consumer
};

struct Call {
    uint64_t no = 0;
    FunctionSig* sig = nullptr;
    Value args[16];
    uint32_t argCount = 0;
    Value ret;
    bool hasRet = false;
    const Value& Arg(size_t n) const;
};

class Arena {
public:
    void* Alloc(size_t size);
    void Reset() { block_ = 0; used_ = 0; }
private:
    std::vector<std::pair<std::unique_ptr<uint8_t[]>, size_t>> blocks_;
    size_t block_ = 0, used_ = 0;
};

class TraceReader {
public:
    enum class Event { Enter, Leave, End };
    explicit TraceReader(const std::string& path, unsigned threads = 0);
    ~TraceReader();
    TraceReader(const TraceReader&) = delete;
    TraceReader& operator=(const TraceReader&) = delete;

    // Values of the returned call live in `arena`; the caller resets it.
    Event Next(Call& call, Arena& arena);
    const std::vector<std::pair<std::string, std::string>>& Properties() const { return properties_; }
    const std::string& EndReason() const { return endReason_; }
    size_t ChunkIndex() const { return chunk_; }
    size_t ChunkCount() const { return chunks_.size(); }

private:
    struct EndOfTrace {};
    struct Slot {
        std::vector<char> data;
        size_t size = 0;
        int64_t chunk = -1;
        bool ok = false;
    };
    void Worker();
    bool NextChunk();
    uint8_t Byte() {
        if (pos_ == end_ && !NextChunk()) throw EndOfTrace{};
        return *pos_++;
    }
    uint64_t Uint() {
        uint64_t v = 0;
        for (unsigned shift = 0;; shift += 7) {
            uint8_t b = Byte();
            v |= uint64_t(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
    }
    int64_t Sint();
    const uint8_t* Bytes(size_t n, Arena& arena);
    std::string Str();
    void ReadValue(Value& out, Arena& arena);
    void ReadDetails(Call& call, Arena& arena);

    int fd_ = -1;
    const uint8_t* map_ = nullptr;
    size_t mapSize_ = 0;
    std::vector<std::pair<size_t, uint32_t>> chunks_;

    std::vector<Slot> slots_;
    std::vector<std::thread> workers_;
    std::mutex mutex_;
    std::condition_variable cv_;
    size_t nextJob_ = 0;
    size_t chunk_ = 0;
    bool started_ = false;
    bool stop_ = false;

    const uint8_t* pos_ = nullptr;
    const uint8_t* end_ = nullptr;
    uint64_t nextCall_ = 0;
    std::string endReason_;
    std::vector<std::pair<std::string, std::string>> properties_;
    std::vector<std::unique_ptr<FunctionSig>> functions_;
    std::vector<std::unique_ptr<StructSig>> structs_;
    std::vector<bool> enums_, bitmasks_, frames_;
};

} // namespace d3dt
