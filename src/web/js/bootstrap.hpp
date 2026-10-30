// src/web/js/bootstrap.hpp -- LE CHUNK D'AMORCE (§12.3).
#pragma once
#include "web/engine/interrupt.hpp"
#include "web/js/compiler.hpp"
#include "web/js/heap.hpp"

namespace sshos::web::js {

// Compile la source de builtins_boot.cpp en mode Bootstrap. nullptr sur erreur,
// `err` renseignée -- ⚠️ UNE ERREUR ICI EST UN DÉFAUT DE CONSTRUCTION, jamais une
// rangée de page (§12.3) : le cas web_js_the_bootstrap_source_compiles la fait
// échouer au démarrage de la suite. Même contrat que Compiler::compile (Chunk* nu,
// §9.2). Appelant de production : Vm::Vm(Heap&) ; en phase C, WindowHeap.
[[nodiscard]] Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err);

}  // namespace sshos::web::js
