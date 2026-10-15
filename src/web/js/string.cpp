// src/web/js/string.cpp
#include "web/js/string.hpp"

#include <cstring>

namespace sshos::web::js {

bool same_text(const Str* a, const Str* b) {
  if (a == b) return true;
  if (a->interned() && b->interned()) return false;   // deux noms distincts : pointeurs distincts
  if (a->hash() != b->hash() || a->length() != b->length()) return false;
  return std::memcmp(a->units(), b->units(), a->length() * sizeof(char16_t)) == 0;
}

uint32_t hash_units(std::u16string_view s) {
  uint32_t h = 2166136261u;
  for (const char16_t u : s) {
    h ^= u;
    h *= 16777619u;
  }
  return h;
}

}  // namespace sshos::web::js
