// src/web/js/bornes.hpp -- LES BORNES PARTAGÉES PAR L'ANALYSEUR DE SCRIPT, JSON ET
// LE MOTEUR DE MOTIFS (§5.5, §11.3, §11.4, §16.1 de la spec du J3). FEUILLE : <cstddef>,
// <cstdint>. Une seule définition : kMaxNestingDepth est « la MÊME » (§11.3) pour les
// trois, et la feuille web/js/regex ne peut pas inclure ast_parser.hpp.
#pragma once
#include <cstddef>
#include <cstdint>

namespace sshos::web::js {

// ⚠️ NON MESURÉE (§16.1). DÉPLACÉE d'ast_parser.hpp (satellite R1), valeur inchangée.
inline constexpr size_t kMaxNestingDepth = 256;
// ⚠️ NON MESURÉE (§16.1). En UNITÉS UTF-16 malgré le nom (celui de la spec, gardé).
// Vérifiée AVANT toute analyse : new RegExp(source) compile un motif construit à
// l'exécution, que kMaxScriptBytes ne borne pas (§11.3).
inline constexpr size_t kMaxPatternBytes = 64u * 1024u;
// ⚠️ NON MESURÉES (§16.1, « à fixer »). Valeurs PROPOSÉES par le plan du satellite,
// relevées au banc à sa tâche R6b (protocole du §16.2). Un PAS = une instruction de
// motif exécutée, une reprise sur retour arrière, ou une unité comparée par une
// rétro-référence ou une course à un caractère. La profondeur est en ENTRÉES de la
// pile de retour arrière (16 octets chacune) : sans elle, `/(a|b)*/` sur 8 Mi unités
// empilerait des centaines de Mio hors du plafond du tas.
inline constexpr uint64_t kMaxBacktrackSteps = 100'000'000;
inline constexpr size_t kMaxBacktrackDepth = size_t(1) << 20;

}  // namespace sshos::web::js
