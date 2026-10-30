// src/web/js/number.hpp -- LES CONVERSIONS NOMBRE <-> TEXTE (§6.4 de la spec).
// FEUILLE : n'inclut que la bibliothèque standard. Extraites de vm.cpp (phase A),
// où l'espace anonyme les rendait inaccessibles aux natifs.
#pragma once
#include <cstddef>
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

// Number.prototype.toFixed (ES5.1 §15.7.4.5), PRÉCONDITION 0 <= f <= 20 et x fini (le natif répond
// avant pour NaN et ±Infinity) ; x >= 10^21 rend nombre_en_texte(x) (étape 7).
// ⚠️ « S'IL Y A DEUX TELS n, PRENDRE LE PLUS GRAND » : un arrondi au demi SUPÉRIEUR sur la valeur
// EXACTE du double. printf arrondit au PAIR sur une égalité exacte (glibc : "%.0f" de 0.5 -> "0",
// de 2.5 -> "2", "%.1f" de 0.25 -> "0.2") ; JS rend "1", "3", "0.3". Retenu : les chiffres EXACTS
// (glibc imprime la décomposition exacte d'un double), arrondis ici.
[[nodiscard]] std::u16string nombre_fixe(double x, int f);
// toExponential (§15.7.4.6), x fini. `f < 0` = « undefined » : autant de chiffres qu'il faut (les
// plus courts qui se relisent, ceux de nombre_en_texte). Même règle d'égalité (le plus grand n).
[[nodiscard]] std::u16string nombre_exponentiel(double x, int f);
// toPrecision (§15.7.4.7), x fini, 1 <= p <= 21. Même règle.
[[nodiscard]] std::u16string nombre_precision(double x, int p);
// parseFloat (§15.1.2.3) : le plus long PRÉFIXE qui est un StrDecimalLiteral, blancs de tête sautés
// (Infinity compris, PAS l'hexadécimal) ; `lu` = unités consommées, blancs compris (0 : NaN).
[[nodiscard]] double prefixe_decimal(std::u16string_view s, size_t& lu);

// WhiteSpace (§7.2) OU LineTerminator (§7.3) : ce que trim(), ToNumber et
// parseInt sautent. ⚠️ U+FEFF en fait partie, U+180E non (ES5.1, Unicode 3).
[[nodiscard]] bool est_blanc(char16_t c);

}  // namespace sshos::web::js
