// Freelancer Decomp: a reimplementation of the Freelancer (2003) game client and engine,
// faithful to the behaviour of the original game.

#pragma once

// 32-bit handle values that name an object by its address.
//
// Retail interfaces such as IFileSystem pass handles as `unsigned long` and return them as `int`,
// and some implementations use the object's address as the handle. That works on Win32, where an
// address fits in 32 bits. On x64 (docs/x64.md) it does not, and the interfaces stay 32-bit, so
// there the value is a 32-bit id from a table instead:
//
// - 32-bit: the address itself, exactly as retail.
// - 64-bit:   an id, the same for the same address until Forget. Ids start at 1, so 0 and
//          0xFFFFFFFF (the interfaces' "none" values) never name an object.
//
// The table belongs to the module that includes this header (each DLL has its own copy), so a
// value must be decoded by the module that made it. Kernel handles (HANDLE) need none of this:
// Windows keeps their values within 32 bits on x64; native kernel handles use a separate facade.

#include <cstdint>

#if defined(_WIN64) || (defined(__linux__) && __SIZEOF_POINTER__ > 4)
#include <mutex>
#include <unordered_map>
#include <limits>
#include <stdexcept>
#endif

// Inline tables and all accessors must stay inside the ELF module that owns handles.
#if defined(__linux__)
#pragma GCC visibility push(hidden)
#endif
namespace HandleValue
{
    using Value = std::uint32_t;
#if defined(_WIN64) || (defined(__linux__) && __SIZEOF_POINTER__ > 4)
    namespace Detail
    {
        struct FTable
        {
            std::mutex Lock;
            std::unordered_map<const void*, Value> Ids;
            std::unordered_map<Value, const void*> Objects;
            Value NextId = 1;
        };

        inline FTable& Table()
        {
            static FTable Instance;
            return Instance;
        }
    }

    // The value that names Object (null gives 0).
    inline Value Of(const void* Object)
    {
        if (Object == nullptr)
            return 0;
        Detail::FTable& Table = Detail::Table();
        std::lock_guard<std::mutex> Guard(Table.Lock);
        const auto Found = Table.Ids.find(Object);
        if (Found != Table.Ids.end())
            return Found->second;
        if (Table.Objects.size() >= std::numeric_limits<Value>::max() - 1ULL)
            throw std::overflow_error("handle id space exhausted");
        Value Id = Table.NextId;
        while (Id == 0 || Id == 0xFFFFFFFFu || Table.Objects.find(Id) != Table.Objects.end())
            Id = Id + 1;
        Table.NextId = Id + 1;
        const auto Added = Table.Ids.emplace(Object, Id);
        try {
            Table.Objects.emplace(Id, Object);
        } catch (...) {
            Table.Ids.erase(Added.first);
            throw;
        }
        return Id;
    }

    // The object a value names, or null for a value this module never made.
    inline const void* ObjectOf(Value Token)
    {
        if (Token == 0)
            return nullptr;
        Detail::FTable& Table = Detail::Table();
        std::lock_guard<std::mutex> Guard(Table.Lock);
        const auto Found = Table.Objects.find(Token);
        return Found != Table.Objects.end() ? Found->second : nullptr;
    }

    // Drops Object's id when the object is freed, so the table does not grow with every address
    // ever used. An address that is used again later gets a new id.
    inline void Forget(const void* Object)
    {
        if (Object == nullptr)
            return;
        Detail::FTable& Table = Detail::Table();
        std::lock_guard<std::mutex> Guard(Table.Lock);
        const auto Found = Table.Ids.find(Object);
        if (Found == Table.Ids.end())
            return;
        Table.Objects.erase(Found->second);
        Table.Ids.erase(Found);
    }
#else
    inline Value Of(const void* Object)
    {
        static_assert(sizeof(void*) <= sizeof(Value), "identity handles must hold pointers");
        return static_cast<Value>(reinterpret_cast<std::uintptr_t>(Object));
    }

    inline const void* ObjectOf(Value Token)
    {
        return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(Token));
    }

    inline void Forget(const void*)
    {
    }
#endif

    // ObjectOf, typed.
    template <class T>
    T* To(Value Token)
    {
        return (T*)(ObjectOf(Token));
    }
}

#if defined(__linux__)
#pragma GCC visibility pop
#endif
