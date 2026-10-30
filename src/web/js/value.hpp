// src/web/js/value.hpp -- FEUILLE : n'inclut que <cstdint>.
#pragma once
#include <cstdint>

namespace sshos::web::js {

// UNE FORME PAR PRODUCTEUR. Chunk (tâche 6), Fun (tâche 7), Args (tâche 8), Box (phase B) et
// Regex (satellite R4) entrent ICI avec la tâche qui les alloue : le switch
// exhaustif de Heap::detruire() refuse alors de compiler sans leur branche.
enum class CellKind : uint8_t { Str, Env, Obj, Arr, Chunk, Fun, Args, Box, Regex };

class Heap;
class Tracer;

// AUCUNE VIRTUELLE, et le destructeur est PROTÉGÉ ET NON VIRTUEL : `delete`
// sur un Cell* NE COMPILE PAS. Seul Heap détruit, et il détruit le TYPE EXACT
// par un switch sur cell_kind() (§6.2 de la spec).
class Cell {
 public:
  [[nodiscard]] CellKind cell_kind() const { return kind_; }
  Cell(const Cell&) = delete;
  Cell& operator=(const Cell&) = delete;

 protected:
  explicit Cell(CellKind k) : kind_(k) {}
  ~Cell() = default;

 private:
  friend class Heap;
  friend class Tracer;
  friend bool is_marked(const Cell* c);   // lue par les tables faibles (heap.hpp)
  CellKind kind_;
  bool marked_ = false;
  uint32_t bytes_ = 0;       // ce que CETTE cellule impute au plafond
  Cell* next_ = nullptr;     // liste intrusive de TOUT l'alloué
#ifndef NDEBUG
  // LE RANG D'ALLOCATION (Debug) : Heap::enfiler le pose. Une écriture sur une
  // cellule de rang < début d'instruction est une écriture sur un objet
  // PRÉEXISTANT -- celle qu'un Retry ne doit jamais suivre (R6).
  uint64_t serie_ = 0;
#endif
};

class Str;
class Obj;
class Fun;

enum class Type : uint8_t { Undefined, Null, Bool, Number, String, Object, Function };

class Value {
 public:
  // ⚠️ LE MEMBRE ACTIF DE L'UNION EST INITIALISÉ (D.2 m29) : sans `c_(nullptr)`,
  // `constexpr Value v{};` est refusé (« incompletely initialized variable »).
  constexpr Value() : t_(Type::Undefined), c_(nullptr) {}
  static constexpr Value undefined() { return Value(); }
  static constexpr Value null() { Value v; v.t_ = Type::Null; return v; }
  static constexpr Value boolean(bool b) { Value v; v.t_ = Type::Bool; v.b_ = b; return v; }
  static constexpr Value number(double d) { Value v; v.t_ = Type::Number; v.d_ = d; return v; }
  static Value string(Str* s);     // JAMAIS nullptr (assert en Debug)
  static Value object(Obj* o);     // JAMAIS nullptr ; vaut pour PlainObj et Arr (un Env n'est
                                   // pas une valeur, un Fun passe par Value::function)
  static Value function(Fun* f);   // JAMAIS nullptr ; défini dans object.cpp, où Fun est complet

  [[nodiscard]] constexpr Type js_type() const { return t_; }
  [[nodiscard]] constexpr bool is_undefined() const { return t_ == Type::Undefined; }
  [[nodiscard]] constexpr bool is_null() const { return t_ == Type::Null; }
  [[nodiscard]] constexpr bool is_nullish() const { return t_ == Type::Undefined || t_ == Type::Null; }
  [[nodiscard]] constexpr bool is_bool() const { return t_ == Type::Bool; }
  [[nodiscard]] constexpr bool is_number() const { return t_ == Type::Number; }
  [[nodiscard]] constexpr bool is_string() const { return t_ == Type::String; }
  [[nodiscard]] constexpr bool is_object() const { return t_ == Type::Object || t_ == Type::Function; }

  // PRÉCONDITIONS, PAS DE VÉRIFICATION : l'appelant vient de lire js_type().
  [[nodiscard]] bool as_bool() const { return b_; }
  [[nodiscard]] double as_number() const { return d_; }
  [[nodiscard]] Str* as_str() const;
  [[nodiscard]] Obj* as_obj() const;            // valable pour Object ET Function
  // LE SEUL POINT QUE LE MARQUEUR LIT. nullptr sur une valeur immédiate.
  [[nodiscard]] Cell* as_cell() const {
    return (t_ == Type::String || t_ == Type::Object || t_ == Type::Function) ? c_ : nullptr;
  }

  bool operator==(const Value&) const = delete;   // === et == de JS ne sont pas ceux de C++

 private:
  Type t_;
  union { Cell* c_; bool b_; double d_; };
};

[[nodiscard]] bool strict_equals(const Value& a, const Value& b);   // ===, ES5.1 §11.9.6
[[nodiscard]] bool same_value(const Value& a, const Value& b);      // SameValue, §9.12 (defineProperty)
[[nodiscard]] bool to_boolean(const Value& v);                      // ne peut pas lever
[[nodiscard]] int32_t to_int32(double d);                           // §9.5
[[nodiscard]] uint32_t to_uint32(double d);                         // §9.6
// ⚠️ IL N'EXISTE PAS DE to_number(const Value&) NI DE to_string(const Value&)
// LIBRES : ToPrimitive peut appeler du JavaScript. Ce sont des OPCODES (§9.4).

}  // namespace sshos::web::js
