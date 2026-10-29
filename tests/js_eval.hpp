// tests/js_eval.hpp -- ÉVALUER ET RENDRE EN TEXTE, PARTAGÉ par les fichiers de
// test de la phase B. Un en-tête de tests/ (pas un test_*.cpp : le glob ne le
// prend pas). N'inclut de web/ que web/js/js.hpp et web/engine/interrupt.hpp
// (couches.py, _test_js_interdit) : il n'inclut PAS harness.hpp, ses
// fonctions lèvent std::runtime_error (ruling de la phase A : REQUIRE ne
// compile que dans une fonction void).
#pragma once
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"
#include "web/js/js.hpp"

namespace jstest {

// UTF-16 -> UTF-8 ; un substitut ISOLÉ devient U+FFFD (comme la frontière du pont).
inline std::string en_utf8(std::u16string_view s) {
  std::string r;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t c = s[i];
    if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      c = 0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00);
      ++i;
    } else if (c >= 0xD800 && c <= 0xDFFF) {
      c = 0xFFFD;
    }
    if (c < 0x80) r += static_cast<char>(c);
    else if (c < 0x800) { r += static_cast<char>(0xC0 | (c >> 6)); r += static_cast<char>(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { r += static_cast<char>(0xE0 | (c >> 12)); r += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                            r += static_cast<char>(0x80 | (c & 0x3F)); }
    else { r += static_cast<char>(0xF0 | (c >> 18)); r += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
           r += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); r += static_cast<char>(0x80 | (c & 0x3F)); }
  }
  return r;
}

// Une valeur en texte : nombres en %.17g (comme l'ev() de la phase A), chaînes
// en UTF-8 SANS guillemets. Pour comparer un nombre au texte de JS, écrire
// `'' + x` dans la source.
inline std::string texte(const sshos::web::js::Value& v) {
  using sshos::web::js::Type;
  switch (v.js_type()) {
    case Type::Undefined: return "undefined";
    case Type::Null: return "null";
    case Type::Bool: return v.as_bool() ? "true" : "false";
    case Type::Number: { char b[64]; std::snprintf(b, sizeof b, "%.17g", v.as_number()); return b; }
    case Type::String: return en_utf8(v.as_str()->view());
    case Type::Object: return "[object]";
    case Type::Function: return "[function]";
  }
  return "?";
}

// "THROW" / "INTERRUPTED" / "ABORT", ou la valeur en texte.
inline std::string ev(sshos::web::js::Vm& vm, std::u16string_view src) {
  using sshos::web::js::Completion;
  sshos::web::Interrupt in;
  const Completion c = vm.eval(src, in);
  switch (c.kind) {
    case Completion::Kind::Normal: return texte(c.value);
    case Completion::Kind::Throw: return "THROW";
    case Completion::Kind::Interrupted: return "INTERRUPTED";
    case Completion::Kind::Abort: return "ABORT";
  }
  return "?";
}

// Le MESSAGE d'une exception non rattrapée (« TypeError: … »), lu en données
// par describe_exception ; lève si la source NE lève PAS.
inline std::string ev_err(sshos::web::js::Vm& vm, std::u16string_view src) {
  using sshos::web::js::Completion;
  sshos::web::Interrupt in;
  const Completion c = vm.eval(src, in);
  if (c.kind != Completion::Kind::Throw) throw std::runtime_error("ev_err : la source n'a pas levé");
  return en_utf8(vm.describe_exception(c.value));
}

}  // namespace jstest
