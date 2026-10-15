// src/web/js/string.hpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <string_view>
#include "web/js/value.hpp"

namespace sshos::web::js {

// UNE CHAÎNE JS : des UNITÉS UTF-16, dans UN SEUL BLOC avec l'en-tête.
// `'é'.length === 1` et une paire de substitution vaut 2 : vrai PAR
// CONSTRUCTION. Les substituts ISOLÉS sont des valeurs légales ici ; c'est la
// frontière du pont (phase C) qui les remplace par U+FFFD.
class Str final : public Cell {
 public:
  [[nodiscard]] size_t length() const { return len_; }
  [[nodiscard]] const char16_t* units() const { return reinterpret_cast<const char16_t*>(this + 1); }
  [[nodiscard]] char16_t unit_at(size_t i) const { return units()[i]; }   // précondition i < length()
  [[nodiscard]] std::u16string_view view() const { return {units(), len_}; }
  [[nodiscard]] uint32_t hash() const { return hash_; }
  [[nodiscard]] bool interned() const { return interned_; }

  // ⚠️ NON MESURÉE (§16.1). Au-delà : RangeError à la concaténation.
  static constexpr size_t kMaxLength = 8u * 1024u * 1024u;

 private:
  friend class Heap;
  explicit Str(uint32_t len, uint32_t hash) : Cell(CellKind::Str), len_(len), hash_(hash) {}
  ~Str() = default;   // privé : seul Heap détruit (delete public refusé)
  uint32_t len_;
  uint32_t hash_;
  bool interned_ = false;
};
static_assert(sizeof(Str) % alignof(char16_t) == 0);

// Égalité de CONTENU. Rapide si les deux sont internées (pointeurs).
[[nodiscard]] bool same_text(const Str* a, const Str* b);
[[nodiscard]] uint32_t hash_units(std::u16string_view s);   // FNV-1a sur les unités

}  // namespace sshos::web::js
