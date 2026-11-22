#pragma once

#include <cstddef>
#include <memory>
#include <utility>

// Some reconstructed host objects reserve a fixed span for a VC6 container.
// A larger native STL control block must not be padded with unsigned subtraction:
// on i686 that can wrap the containing object's size while constructors still
// write past its allocation. Own a real native container out of line instead.
// This is host storage only; it is never serialized as a retail container image.
template<class Container, std::size_t Bytes>
class NativeContainerSlot
{
    static_assert(Bytes > sizeof(std::unique_ptr<Container>), "container slot requires pointer and padding");
    std::unique_ptr<Container> value = std::make_unique<Container>();
    unsigned char padding[Bytes-sizeof(std::unique_ptr<Container>)]{};
public:
    NativeContainerSlot() = default;
    NativeContainerSlot(const NativeContainerSlot& other)
        : value(std::make_unique<Container>(*other.value)) {}
    NativeContainerSlot& operator=(const NativeContainerSlot& other)
    { *value = *other.value; return *this; }
    operator Container&() { return *value; }
    operator const Container&() const { return *value; }
    auto begin() { return value->begin(); }
    auto begin() const { return value->begin(); }
    auto end() { return value->end(); }
    auto end() const { return value->end(); }
    template<class Key> auto find(const Key& key) { return value->find(key); }
    template<class Key> auto find(const Key& key) const { return value->find(key); }
    template<class Value> auto insert(Value&& item) { return value->insert(std::forward<Value>(item)); }
    template<class Key> decltype(auto) operator[](Key&& key)
    { return (*value)[std::forward<Key>(key)]; }
    auto size() const { return value->size(); }
    bool empty() const { return value->empty(); }
    void clear() { value->clear(); }
};
