// src/web/js/bootstrap.hpp -- LE CHUNK D'AMORCE (§12.3).
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "web/engine/interrupt.hpp"
#include "web/js/compiler.hpp"
#include "web/js/heap.hpp"

namespace sshos::web::js {

// L'IMAGE D'AMORCE (12a étape 8, déclenchée en 12c par la règle 12a-8 : la
// compilation de la source dépassait 2 ms en Release). La source se compile UNE
// fois par processus, dans un tas TEMPORAIRE, et le Chunk est recopié HORS du
// tas : du code, des nombres, des textes, des programmes de motifs. Aucune
// cellule, aucun pointeur vers un tas : l'image se partage entre tous les tas du
// processus, en lecture seule.
struct BootstrapImage {
  // Une constante : un nombre, ou une chaîne -- `nom` dit si elle était INTERNÉE
  // (un nom du bytecode : cst_nom) ou non (le CONTENU d'un littéral : cst_chaine,
  // §7.1 -- jamais interné). Le scellement refait la même chose.
  struct Constante {
    std::variant<double, std::u16string> valeur;
    bool nom = false;
  };
  // Un FunctionTemplate (chunk.hpp), ses noms en texte (tous internés au scellement).
  struct Gabarit {
    uint32_t entree = 0;
    std::optional<std::u16string> nom;   // absent : anonyme
    std::vector<std::u16string> parametres;
    std::vector<std::u16string> vars;
    std::vector<uint32_t> fonctions;
    uint8_t flags = 0;
    uint32_t ligne = 0;
  };
  std::vector<uint8_t> code;
  std::vector<Constante> constantes;
  std::vector<Gabarit> gabarits;
  std::vector<std::pair<uint32_t, uint32_t>> lignes;
  std::vector<std::pair<uint32_t, uint32_t>> noms_appeles;
  std::vector<RegexProgram> motifs;   // satellite R4a : des vecteurs et un texte, copiables
  // FAUX : la source n'a pas compilé -- un DÉFAUT DE CONSTRUCTION, `erreur` le
  // nomme ; chaque Vm du processus fera naufrage (§12.3).
  bool valide = false;
  CompileError erreur;
};

// L'image du processus : une STATIQUE LOCALE de fonction (aucun constructeur
// global ; RLIMIT_NPROC = 0 : aucun fil, l'initialisation gardée suffit),
// produite au PREMIER appel en compilant dans un Heap temporaire.
[[nodiscard]] const BootstrapImage& bootstrap_image();

// SCELLER l'image dans `h` : chaque nom interné, chaque contenu en new_string,
// puis new_chunk. nullptr si l'image n'est pas valide, ou au plafond du tas --
// rien n'est alors retenu (les chaînes déjà faites sont des déchets). Aucune
// collecte ne peut tomber pendant le scellement (le tas ne collecte qu'aux
// points de sûreté de la machine) : les chaînes non encore enracinées tiennent.
// `err` (facultative) : l'erreur de compilation de l'image (`image.erreur`) si
// elle n'est pas valide, ou le plafond nommé (`heap` vrai).
[[nodiscard]] Chunk* seal_bootstrap(Heap& h, const BootstrapImage& image, CompileError* err = nullptr);

// POUR LES TESTS SEULEMENT (revue de 12c, M1 et M2) : une image produite d'une
// AUTRE source (une amorce fautive, une amorce à motif) -- le même chemin que
// bootstrap_image() --, et la source de l'amorce, pour la comparer à son image.
[[nodiscard]] BootstrapImage bootstrap_image_from_source_for_tests(std::u16string_view source);
[[nodiscard]] std::u16string_view bootstrap_source_for_tests();

// LE CHUNK D'AMORCE de `h` : seal_bootstrap(h, bootstrap_image()). nullptr sur
// erreur, `err` renseignée -- ⚠️ UNE ERREUR ICI EST UN DÉFAUT DE CONSTRUCTION
// (la source ne compile pas), ou le plafond du tas ; jamais une rangée de page
// (§12.3) : le cas web_js_the_bootstrap_source_compiles la fait échouer au
// démarrage de la suite. Même contrat que Compiler::compile (Chunk* nu, §9.2).
// `in` n'est plus lu : l'image se compile sans source d'arrêt, une fois.
// Appelant de production : Vm::Vm(Heap&) ; en phase C, WindowHeap.
//
// ⚠️ L'ENRACINEMENT : le Chunk rendu n'est tenu par RIEN. Vm::Vm(Heap&) l'exécute
// aussitôt (aucune collecte entre les deux) et le garde dans amorce_. Un appelant
// qui le partage entre plusieurs Vm (Vm(Heap&, Chunk*) ; WindowHeap en phase C)
// doit l'ENRACINER LUI-MÊME (une RootSource) tant qu'il compte le réutiliser :
// une Vm ne le tient que de sa naissance à sa mort (vm.hpp, Vm(Heap&, Chunk*)).
// L'IMAGE, elle, n'a pas besoin d'être enracinée : elle n'est pas dans un tas --
// re-sceller est toujours possible (une collecte qui libère le Chunk ne perd
// que ce Chunk-là).
[[nodiscard]] Chunk* compile_bootstrap(Heap& h, Interrupt& in, CompileError& err);

}  // namespace sshos::web::js
