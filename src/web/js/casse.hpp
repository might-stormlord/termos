// src/web/js/casse.hpp -- LA CASSE D'UNICODE, SANS LOCALE (§11.7, ES5.1
// §15.5.4.16-.19 et §15.10.2.8). Lit case_table.hpp (généré).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include "web/engine/interrupt.hpp"

namespace sshos::web::js {

enum class Casse : uint8_t { Ok, Interrompu, TropLongue };

// UNE CHAÎNE ENTIÈRE, avec les expansions INCONDITIONNELLES (ß -> SS, İ -> i̇).
// ⚠️ PAS de sigma final ni de règle turque : écart DÉLIBÉRÉ n° 3 (§20.1).
// Les unités de substitution sont recopiées telles quelles (ES5.1 §15.5.4.16).
// `out` est vidé puis rempli ; TropLongue dès que out dépasserait `max_unites`
// (l'appelant passe Str::kMaxLength et lève une RangeError) ; Interrompu sur
// in.stopped() (in.poll() toutes les 1 024 unités) -- `out` est alors indéfini.
[[nodiscard]] Casse vers_majuscules(std::u16string_view s, Interrupt& in, std::u16string& out,
                                    size_t max_unites);
[[nodiscard]] Casse vers_minuscules(std::u16string_view s, Interrupt& in, std::u16string& out,
                                    size_t max_unites);

// Canonicalize (ES5.1 §15.10.2.8), pour `/…/i` (satellite R3). ⚠️ DEUX clauses
// qu'un toUpperCase n'a pas (D.2 m21) : une majuscule de PLUS d'une unité est
// rejetée (ß reste ß), et un ch >= 128 dont la majuscule est < 128 reste ch
// (ſ U+017F ne se replie PAS sur S ; K U+212A n'a pas de majuscule distincte).
// ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le satellite RegExp
// (tâche R3 de son plan) ; retirer cette mention à son arrivée.
[[nodiscard]] char16_t canonicaliser(char16_t ch);

}  // namespace sshos::web::js
