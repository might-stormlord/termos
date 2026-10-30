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
//
// ⚠️ L'ENRACINEMENT : le Chunk rendu n'est tenu par RIEN. Vm::Vm(Heap&) l'exécute
// aussitôt (aucune collecte entre les deux) et le garde dans amorce_. Un appelant
// qui le partage entre plusieurs Vm (Vm(Heap&, Chunk*) ; WindowHeap en phase C)
// doit l'ENRACINER LUI-MÊME (une RootSource) tant qu'il compte le réutiliser :
// une Vm ne le tient que de sa naissance à sa mort (vm.hpp, Vm(Heap&, Chunk*)).
[[nodiscard]] Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err);

}  // namespace sshos::web::js
