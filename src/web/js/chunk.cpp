// src/web/js/chunk.cpp -- la table des lignes et le désassemblage de test.
#include "web/js/chunk.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "web/js/native.hpp"
#include "web/js/opcode.hpp"
#include "web/js/string.hpp"

namespace sshos::web::js {

uint32_t Chunk::line_of(uint32_t pc) const {
  // La DERNIÈRE entrée dont le décalage est <= pc.
  auto it = std::upper_bound(lignes.begin(), lignes.end(), pc,
                             [](uint32_t p, const std::pair<uint32_t, uint32_t>& e) { return p < e.first; });
  if (it == lignes.begin()) return 0;
  return std::prev(it)->second;
}

Str* Chunk::callee_name_at(uint32_t pc) const {
  auto it = std::lower_bound(noms_appeles.begin(), noms_appeles.end(), pc,
                             [](const std::pair<uint32_t, uint32_t>& e, uint32_t p) { return e.first < p; });
  if (it == noms_appeles.end() || it->first != pc || it->second >= constantes.size()) return nullptr;
  const Value& v = constantes[it->second];
  return v.is_string() ? v.as_str() : nullptr;
}

namespace {

uint32_t lire_u32(const std::vector<uint8_t>& code, size_t i) {
  return static_cast<uint32_t>(code[i]) | static_cast<uint32_t>(code[i + 1]) << 8 |
         static_cast<uint32_t>(code[i + 2]) << 16 | static_cast<uint32_t>(code[i + 3]) << 24;
}

// UTF-16 → UTF-8, pour l'affichage seul (un substitut isolé devient U+FFFD).
std::string en_utf8(std::u16string_view s) {
  std::string r;
  for (size_t i = 0; i < s.size(); ++i) {
    uint32_t cp = s[i];
    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i + 1] - 0xDC00);
      ++i;
    } else if (cp >= 0xD800 && cp <= 0xDFFF) {
      cp = 0xFFFD;
    }
    if (cp < 0x80) {
      r += static_cast<char>(cp);
    } else if (cp < 0x800) {
      r += static_cast<char>(0xC0 | (cp >> 6));
      r += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      r += static_cast<char>(0xE0 | (cp >> 12));
      r += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      r += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      r += static_cast<char>(0xF0 | (cp >> 18));
      r += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      r += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      r += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  return r;
}

// Un nombre comme JavaScript l'écrirait, au plus court qui relit la même valeur.
std::string nombre(double d) {
  if (std::isnan(d)) return "NaN";
  if (std::isinf(d)) return d < 0 ? "-Infinity" : "Infinity";
  if (d == 0) return "0";   // -0 aussi : JavaScript écrit `0` (ES5.1 §9.8.1)
  char buf[40];
  if (d == std::floor(d) && std::fabs(d) < 1e21) {
    std::snprintf(buf, sizeof buf, "%.0f", d);
    return buf;
  }
  for (int p = 1; p <= 17; ++p) {
    std::snprintf(buf, sizeof buf, "%.*g", p, d);
    if (std::strtod(buf, nullptr) == d) break;
  }
  return buf;
}

std::string valeur(const Value& v) {
  switch (v.js_type()) {
    case Type::Number: return nombre(v.as_number());
    case Type::String: return "\"" + en_utf8(v.as_str()->view()) + "\"";
    case Type::Undefined: return "undefined";
    case Type::Null: return "null";
    case Type::Bool: return v.as_bool() ? "true" : "false";
    case Type::Object:
    case Type::Function: return "<objet>";
  }
  return "?";
}

// L'opérande u32 de ces opcodes est un NOM de la table de constantes.
bool opere_sur_un_nom(Op op) {
  switch (op) {
    case Op::GetName: case Op::GetNameCall: case Op::TypeofName: case Op::SetName:
    case Op::DeleteName: case Op::DeclLexical: case Op::InitLexical: case Op::GetProp:
    case Op::SetProp: case Op::DeleteProp: case Op::InitProp: case Op::InitGetter:
    case Op::InitSetter: case Op::PushCatchScope:
      return true;
    default:
      return false;
  }
}

}  // namespace

std::string disassemble_for_tests(const Chunk& c) {
  std::string r;
  size_t pc = 0;
  while (pc < c.code.size()) {
    const uint8_t brut = c.code[pc];
    if (brut >= kOpCount) {
      r += "<opcode " + std::to_string(brut) + ">\n";
      ++pc;
      continue;
    }
    const Op op = static_cast<Op>(brut);
    const OpInfo& info = kOpInfo[brut];
    r += info.nom;
    const size_t longueur = op_length(op);
    if (pc + longueur > c.code.size()) {
      r += " <tronqué>\n";
      break;
    }
    switch (info.operande) {
      case Operande::Aucun: break;
      case Operande::U8: r += " " + std::to_string(c.code[pc + 1]); break;
      case Operande::U32:
      case Operande::U32U8: {
        const uint32_t x = lire_u32(c.code, pc + 1);
        if (op == Op::CallIntrinsic) {
          // `CallIntrinsic %Nom argc` : le NativeId en clair.
          r += x < kNativeCount ? " %" + en_utf8(kNatives[x].nom) : " <natif " + std::to_string(x) + ">";
          r += " " + std::to_string(c.code[pc + 5]);
          break;
        }
        if (op == Op::Const || opere_sur_un_nom(op)) {
          if (x >= c.constantes.size()) {
            r += " <constante " + std::to_string(x) + " hors table>";
          } else if (op == Op::Const) {
            r += " " + valeur(c.constantes[x]);
          } else if (c.constantes[x].is_string()) {
            r += " " + en_utf8(c.constantes[x].as_str()->view());
          } else {
            r += " <nom non chaîne>";
          }
        } else {
          r += " " + std::to_string(x);
        }
        if (info.operande == Operande::U32U8) r += c.code[pc + 5] != 0 ? " const" : " let";
        break;
      }
    }
    r += "\n";
    pc += longueur;
  }
  return r;
}

}  // namespace sshos::web::js
