// src/web/js/regex/regex.cpp -- LA COMPTABILITÉ ET LE DÉSASSEMBLAGE DU PROGRAMME (tâche R1).
#include <cstdio>
#include <iterator>
#include <string>
#include "web/js/regex/regex.hpp"

namespace sshos::web::js {
namespace {

constexpr const char* kNoms[] = {
  "Char", "CharCI", "Any", "Class", "Bol", "Eol", "WordB", "NotWordB", "Backref", "Split", "Jump", "Save",
  "RepeatInit", "RepeatStart", "RepeatEnter", "RepeatEnd", "RepeatChar", "LookStart", "LookEnd", "Match",
};
static_assert(std::size(kNoms) == kRxOpCount, "une instruction sans son nom NE COMPILE PAS");

std::string unite(char16_t c) {
  if (c >= 0x21 && c < 0x7F && c != u'\\' && c != u']' && c != u'-' && c != u'^') return std::string(1, static_cast<char>(c));
  char b[8];
  std::snprintf(b, sizeof b, "\\u%04X", static_cast<unsigned>(c));
  return b;
}

std::string quant(const RxQuant& q, uint32_t iq) {
  std::string s = "q" + std::to_string(iq) + "{" + std::to_string(q.min) + "," +
                  (q.max == kRxInfini ? std::string("inf") : std::to_string(q.max)) + "}";
  return q.gourmand ? s : s + "?";
}

}  // namespace

size_t RegexProgram::octets() const {
  return sizeof(RegexProgram) + code.capacity() * sizeof(RxInstr) + quants.capacity() * sizeof(RxQuant) +
         plages.capacity() * sizeof(RxPlage) + classes.capacity() * sizeof(RxClasse) +
         source.capacity() * sizeof(char16_t);
}

std::string regex_disassemble_for_tests(const RegexProgram& p) {
  std::string out;
  for (uint32_t pc = 0; pc < p.code.size(); ++pc) {
    const RxInstr& i = p.code[pc];
    std::string l = kNoms[static_cast<size_t>(i.op)];
    const uint32_t cible = pc + static_cast<uint32_t>(i.b);
    switch (i.op) {
      case RxOp::Char: case RxOp::CharCI: l += " " + unite(static_cast<char16_t>(i.a)); break;
      case RxOp::Class: {
        const RxClasse& k = p.classes[i.a];
        l += i.b ? " ^[" : " [";
        for (uint32_t r = k.premiere; r < k.premiere + k.n; ++r) {
          l += unite(p.plages[r].debut);
          if (p.plages[r].fin != p.plages[r].debut) l += "-" + unite(p.plages[r].fin);
        }
        l += "]";
        break;
      }
      case RxOp::Backref: case RxOp::Save: l += " " + std::to_string(i.a); break;
      case RxOp::Split: case RxOp::Jump: l += " " + std::to_string(cible); break;
      case RxOp::RepeatInit: case RxOp::RepeatEnter: case RxOp::RepeatChar: l += " " + quant(p.quants[i.a], i.a); break;
      case RxOp::RepeatStart: case RxOp::RepeatEnd: l += " " + quant(p.quants[i.a], i.a) + " " + std::to_string(cible); break;
      case RxOp::LookStart: l += std::string(i.a ? " = " : " ! ") + std::to_string(cible); break;
      default: break;
    }
    out += std::to_string(pc) + " " + l + "\n";
  }
  return out;
}

}  // namespace sshos::web::js
