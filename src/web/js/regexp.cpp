// src/web/js/regexp.cpp -- voir regexp.hpp.
#include "web/js/regexp.hpp"

#include <cassert>
#include <utility>

#include "web/js/vm.hpp"

namespace sshos::web::js {

Regex* regexp_instancier(Vm& vm, Obj* proto, std::unique_ptr<RegexProgram> propre, Chunk* porteur,
                         uint32_t indice) {
  Heap& h = vm.heap();
  const RegexProgram& p = propre ? *propre : *porteur->motifs[indice];
  // 1. TOUTES les allocations, dans l'ordre où un refus ne laisse rien derrière
  //    (une Str seule est un déchet ordinaire ; aucune collecte ne tombe DANS une
  //    instruction, §9.2 -- ce Str* nu ne peut pas pendre d'ici à son add_own).
  Str* source = h.new_string(p.source);
  if (source == nullptr) return nullptr;
  Regex* r = propre ? h.new_regex(proto, std::move(propre)) : h.new_regex_literal(proto, porteur, indice);
  if (r == nullptr || !r->reserve_own(h, 5)) return nullptr;
  // 2. Les écritures -- sur la cellule NEUVE seulement ; après reserve_own, add_own
  //    ne peut plus échouer faute de tas (object.hpp).
  const uint8_t fige = 0;   // ni inscriptible, ni énumérable, ni configurable
  const uint8_t d = r->program().drapeaux;
  bool ok = r->add_own(h, vm.atome(Vm::kSource), Value::string(source), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kGlobal), Value::boolean((d & kRegexGlobal) != 0), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kIgnoreCase), Value::boolean((d & kRegexIgnoreCase) != 0), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kMultiline), Value::boolean((d & kRegexMultiline) != 0), fige);
  ok = ok && r->add_own(h, vm.atome(Vm::kLastIndex), Value::number(0), kWritable);
  assert(ok && "add_own après reserve_own(5) ne peut pas échouer");
  return ok ? r : nullptr;
}

}  // namespace sshos::web::js
