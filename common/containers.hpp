#pragma once

#include "allocator.hpp"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <type_traits>

struct Hasher {
  uint64_t state = 0xcbf29ce484222325;

  void hash_raw(uint8_t *bytes, size_t len) {
    for (size_t i = 0; i < len; i++) {
      state = state ^ bytes[i];
      state = state * 0x100000001b3;
    }
  }

  template <typename T> void hash(T *ptr) {
    hash_raw((uint8_t *)ptr, sizeof(T));
  }
};

template <typename T> struct Slice {
  T *ptr;
  size_t len;

  Slice<uint8_t> &operator=(const char *s) {
    this->ptr = (uint8_t *)s;
    this->len = strlen(s);
    return *this;
  }
  Slice<uint8_t> &operator=(std::string s) {
    this->ptr = (uint8_t *)s.data();
    this->len = s.size();
    return *this;
  }

  T &operator[](size_t index) {
    if (index >= this->len) {
      std::cerr << "Index out of bounds" << std::endl;
      std::abort();
    }
    return ptr[index];
  }
  const T &operator[](size_t index) const {
    if (index >= this->len) {
      std::cerr << "Index out of bounds" << std::endl;
      std::abort();
    }
    return ptr[index];
  };

  Slice<T> range(size_t start, size_t end) const {
    return Slice<T>{.ptr = this->ptr + start, .len = end - start + 1};
  }

  bool compare(Slice<T> other) {
    return this->len == other.len &&
           memcmp(this->ptr, other.ptr, this->len) == 0;
  }

  bool compare(const char *other) {
    size_t olen = strlen(other);
    return this->len == olen && memcmp(this->ptr, other, this->len) == 0;
  }
};

using String = Slice<uint8_t>;
String str(const char *s);
String str(std::string s);

template <typename T> struct ArrayList {
  Slice<T> data = {nullptr, 0};
  size_t length = 0;
  Allocator *allocator = nullptr;

  void init(Allocator *allocator, size_t capacity) {
    this->allocator = allocator;
    this->data.len = capacity;
    this->data.ptr = (T *)allocator->alloc(sizeof(T) * this->data.len);
    this->length = 0;
  }
  void deinit() {
    assert(this->data.ptr != nullptr &&
           "Attempted to deinitialize uninitialized ArrayList");

    allocator->_free((uint8_t *)this->data.ptr);
    this->data.ptr = nullptr;
  }

  void push(T value) {
    if (this->length == this->data.len) {
      this->data.len *= 2;
      this->data.ptr = (T *)allocator->_realloc((uint8_t *)this->data.ptr,
                                                sizeof(T) * this->data.len);
    }

    this->data.ptr[this->length] = value;
    this->length += 1;
  }

  void insert(T value, size_t index) {
    if (this->length == this->data.len) {
      this->data.len *= 2;
      this->data.ptr = (T *)allocator->_realloc((uint8_t *)this->data.ptr,
                                                sizeof(T) * this->data.len);
    }

    for (size_t i = this->length; i > index; i--) {
      this->data.ptr[i] = this->data.ptr[i - 1];
    }

    this->data.ptr[index] = value;
    if (this->length != 0) {
      this->length += 1;
    }
  }

  void remove(size_t index) {
    for (size_t i = index; i < this->length - 1; i++) {
      this->data.ptr[i] = this->data.ptr[i + 1];
    }

    this->length -= 1;
  }

  T pop() {
    this->length -= 1;
    return this->data.ptr[this->length];
  }

  inline T get(size_t index) { return *this->getPtr(index); }

  T *getPtr(size_t index) {
    if (this->length <= index) {
      std::cerr << "Index out of bounds. " << index << " >= " << this->length
                << "\n";
      std::abort();
    }

    return this->data.ptr + index;
  }

  inline T getUnchecked(size_t index) { return *this->getPtrUnchecked(index); }

  inline T *getPtrUnchecked(size_t index) { return this->data.ptr + index; }

  T *back() {
    if (this->length == 0) {
      std::cerr << "Cannot index back of empty ArrayList\n";
      std::abort();
    }

    return this->data.ptr + this->length - 1;
  }

  Slice<T> slice() { return this->data.range(0, this->length - 1); }
};

struct DynamicArena {
  struct Chunk {
    uint8_t *ptr = nullptr;
    size_t used = 0;
  };

  Chunk *chunks = nullptr;
  size_t min_chunk_size = 0;
  size_t chunk_count = 0;
  Allocator *allocator = nullptr;

  void init(Allocator *allocator, size_t min_chunk_size) {
    this->allocator = allocator;
    this->chunks = (Chunk *)allocator->alloc(sizeof(Chunk));
    this->chunks[0] = {
        .ptr = allocator->alloc(min_chunk_size),
        .used = 0,
    };
    this->min_chunk_size = min_chunk_size;
    this->chunk_count = 1;
  }
  void deinit() {
    assert(this->chunks != nullptr &&
           "Attempted to deinitialize uninitialized DynamicArena");

    for (size_t i = 0; i < this->chunk_count; i++) {
      allocator->_free(this->chunks[i].ptr);
    }
    allocator->_free((uint8_t *)this->chunks);
    this->chunks = nullptr;
  }

  uint8_t *alloc(size_t size) {
    Chunk *chunk = this->chunks + this->chunk_count - 1;
    if (size >= (min_chunk_size - chunk->used)) {
      chunk = addChunk(std::max(size, min_chunk_size));
    }

    uint8_t *out = chunk->ptr + chunk->used;
    chunk->used += size;
    return out;
  }

  Chunk *addChunk(size_t size) {
    Chunk *new_chunks = (Chunk *)allocator->alloc(this->chunk_count + 1);
    memcpy(new_chunks, this->chunks, this->chunk_count * sizeof(Chunk));
    this->chunk_count += 1;
    return this->chunks + this->chunk_count - 1;
  }
};

template <typename K, typename V> struct HashMap {
  struct Slot {
    bool tombstone = false;
    bool alive = false;
    uint64_t hashcode = 0;
    K key;
    V value;
  };

  Allocator *allocator = nullptr;
  Slot *slots = nullptr;
  size_t slot_capacity = 0;

  void init(Allocator *allocator, size_t slot_capacity) {
    this->allocator = allocator;
    this->slot_capacity = slot_capacity;
    this->slots = (Slot *)allocator->alloc(sizeof(Slot) * this->slot_capacity);
    memset(this->slots, 0, sizeof(Slot) * this->slot_capacity);
  }
  void deinit() {
    assert(this->slots != nullptr &&
           "Attempted to deinitialize uninitialized HashMap");

    allocator->_free((uint8_t *)this->slots);
    this->slots = nullptr;
  }

  void insert(K key, V value) {
    uint64_t hashcode = hash(key);
    Slot *slot = getSlot(hashcode, false);
    if (slot == nullptr) {
      resize(this->slot_capacity * 2);
      slot = getSlot(hashcode, false);
      assert(slot != nullptr && "Failed to allocate slot.");
    }

    slot->key = key;
    slot->value = value;
  }

  V *get(K key) {
    uint64_t hashcode = hash(key);
    Slot *slot = getSlot(hashcode, true);
    if (slot == nullptr) {
      return nullptr;
    }

    return &slot->value;
  }

  void remove(K key) {
    uint64_t hashcode = hash(key);
    Slot *slot = getSlot(hashcode, true);
    if (slot == nullptr) {
      return;
    }

    slot->alive = false;
    slot->tombstone = true;
  }

  uint64_t hash(K k) {
    Hasher hasher;
    if constexpr (std::is_same_v<K, String>) {
      String s = k;
      hasher.hash_raw(s.ptr, s.len);
    } else {
      hasher.hash(&k);
    }
    return hasher.state;
  }

  Slot *getSlot(uint64_t hashcode, bool get) {
    size_t slot_idx = hashcode % this->slot_capacity;
    Slot *slot = this->slots + slot_idx;

    for (size_t i = 0; i < this->slot_capacity; i++) {
      if ((!slot->alive && (!get || !slot->tombstone)) ||
          slot->hashcode == hashcode) {
        break;
      }
      slot_idx += 1;
      slot = this->slots + slot_idx % this->slot_capacity;
    }

    if (!slot->alive) {
      if (get) {
        return nullptr;
      }

      slot->alive = true;
      slot->tombstone = false;
      slot->hashcode = hashcode;
    } else if (slot->hashcode != hashcode) {
      return nullptr;
    }

    return slot;
  }

  void resize(size_t new_capacity) {
    Slot *new_slots = (Slot *)allocator->alloc(sizeof(Slot) * new_capacity);
    memset(new_slots, 0, sizeof(Slot) * new_capacity);

    for (size_t i = 0; i < this->slot_capacity; i++) {
      Slot *old_slot = this->slots + i;
      size_t new_slot_idx = old_slot->hashcode % new_capacity;
      Slot *new_slot = new_slots + new_slot_idx;
      while (new_slot->alive) {
        new_slot_idx = (new_slot_idx + 1) % new_capacity;
        new_slot = new_slots + new_slot_idx;
      }

      new_slot->alive = true;
      new_slot->hashcode = old_slot->hashcode;
      new_slot->key = old_slot->key;
      new_slot->value = old_slot->value;
    }

    allocator->_free((uint8_t *)this->slots);
    this->slots = new_slots;
    this->slot_capacity = new_capacity;
  }
};
