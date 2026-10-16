// src/web/js/value.cpp -- égalités, booléen, conversions entières (ES5.1 §9, §11.9.6).
#include "web/js/value.hpp"

#include <cassert>
#include <cmath>

#include "web/js/object.hpp"
#include "web/js/string.hpp"

namespace sshos::web::js {

Value Value::string(Str* s) {
  assert(s != nullptr);
  Value v;
  v.t_ = Type::String;
  v.c_ = s;
  return v;
}

Value Value::object(Obj* o) {
  assert(o != nullptr);
  assert(o->cell_kind() != CellKind::Fun);   // un Fun passe par Value::function : typeof en dépend
  Value v;
  v.t_ = Type::Object;
  v.c_ = o;
  return v;
}

Str* Value::as_str() const { return static_cast<Str*>(c_); }
Obj* Value::as_obj() const { return static_cast<Obj*>(c_); }

bool strict_equals(const Value& a, const Value& b) {
  if (a.js_type() != b.js_type()) return false;
  switch (a.js_type()) {
    case Type::Undefined:
    case Type::Null: return true;
    case Type::Bool: return a.as_bool() == b.as_bool();
    case Type::Number: return a.as_number() == b.as_number();   // NaN != NaN, 0 == -0
    case Type::String: return same_text(a.as_str(), b.as_str());
    case Type::Object:
    case Type::Function: return a.as_cell() == b.as_cell();
  }
  return false;
}

bool same_value(const Value& a, const Value& b) {
  if (a.is_number() && b.is_number()) {
    const double x = a.as_number(), y = b.as_number();
    if (std::isnan(x) && std::isnan(y)) return true;
    if (x == 0.0 && y == 0.0) return std::signbit(x) == std::signbit(y);
    return x == y;
  }
  return strict_equals(a, b);
}

bool to_boolean(const Value& v) {
  switch (v.js_type()) {
    case Type::Undefined:
    case Type::Null: return false;
    case Type::Bool: return v.as_bool();
    case Type::Number: return v.as_number() != 0.0 && !std::isnan(v.as_number());
    case Type::String: return v.as_str()->length() != 0;
    case Type::Object:
    case Type::Function: return true;
  }
  return false;
}

namespace {
// ToUint32 : tronquer vers zéro, réduire modulo 2^32 (fmod est exact).
uint32_t modulo_2_32(double d) {
  if (!std::isfinite(d)) return 0;
  double t = std::trunc(d);
  t = std::fmod(t, 4294967296.0);
  if (t < 0) t += 4294967296.0;
  return static_cast<uint32_t>(t);
}
}  // namespace

int32_t to_int32(double d) { return static_cast<int32_t>(modulo_2_32(d)); }
uint32_t to_uint32(double d) { return modulo_2_32(d); }

}  // namespace sshos::web::js
