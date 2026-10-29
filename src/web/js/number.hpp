// src/web/js/number.hpp -- LES CONVERSIONS NOMBRE <-> TEXTE (§6.4 de la spec).
// FEUILLE : n'inclut que la bibliothèque standard. Extraites de vm.cpp (phase A),
// où l'espace anonyme les rendait inaccessibles aux natifs.
#pragma once
#include <string>
#include <string_view>

namespace sshos::web::js {

// ToString D'UN NOMBRE (ES5.1 §9.8.1). La PLUS COURTE écriture décimale qui se
// relit et, parmi les plus courtes, la plus proche ; exponentiel si n > 21 ou
// n <= -6, exposant sans zéro de remplissage, -0 -> "0". ⚠️ Pas `%.17g` : il
// rend 0.30000000000000004 pour 0.3 et 17 chiffres pour 2^-24 (§6.4).
[[nodiscard]] std::u16string nombre_en_texte(double d);

// ToNumber D'UNE CHAÎNE (ES5.1 §9.3.1) : blancs autour, vide -> 0, Infinity
// signé, hexadécimal sans signe, décimal ; tout le reste -> NaN. La grammaire
// est VÉRIFIÉE avant strtod, qui accepterait "inf", "nan" et "0x1p3".
[[nodiscard]] double texte_en_nombre(std::u16string_view s);

// Number.prototype.toString(radix) (ES5.1 §15.7.4.2), PRÉCONDITION 2 <= radix
// <= 36 ; radix 10 rend nombre_en_texte(d). La norme laisse l'algorithme libre
// pour radix != 10 ; retenu : celui de V8 (chiffres fractionnaires jusqu'à la
// précision du double, arrondi au pair) -- le même texte que les navigateurs.
[[nodiscard]] std::u16string nombre_en_base(double d, int radix);

// WhiteSpace (§7.2) OU LineTerminator (§7.3) : ce que trim(), ToNumber et
// parseInt sautent. ⚠️ U+FEFF en fait partie, U+180E non (ES5.1, Unicode 3).
[[nodiscard]] bool est_blanc(char16_t c);

}  // namespace sshos::web::js
