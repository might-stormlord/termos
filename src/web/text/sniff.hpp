#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string_view>

#include "web/text/encoding.hpp"

namespace sshos::web::text {

// LE PRÉ-BALAYAGE, BORNÉ. 1024 octets : la valeur de la norme, et elle borne
// aussi le coût du REDÉMARRAGE d'encodage -- au-delà, un <meta charset> tardif
// coûte une reconstruction complète de l'arbre, ce qui est le prix juste pour
// une page qui ment sur son propre encodage.
inline constexpr size_t kSniffBytes = 1024;

// LE BOM SEUL, SANS REGARDER LE BALISAGE. C'est ce que web/loader appelle.
// ⚠️ FF FE et FE FF rendent nullopt : les deux UTF-16 appartiennent au
// SATELLITE d'encodages hérités (J5a, décision 3). Rendre « UTF-8 » par repli
// serait un mensonge silencieux ; nullopt laisse le défaut s'appliquer et la
// page être visiblement illisible.
[[nodiscard]] std::optional<Encoding> bom(std::string_view head);

// L'ÉTIQUETTE PORTÉE PAR UN <meta>, VUE À TRAVERS UN ACCESSEUR D'ATTRIBUT qui
// rend la valeur d'un nom, ou une vue VIDE si l'attribut est absent.
// ⚠️ CET ACCESSEUR N'EST PAS UNE COQUETTERIE : le second appelant est
// TreeBuilder::accept() (§6, le <meta> tardif), qui tient des html::Attribute,
// et l'arête web/text -> web/html est INTERDITE (§4.3, couches.py). Sans lui,
// la règle « charset, sinon http-equiv=content-type + content » serait écrite
// dans deux modules et divergerait au premier correctif.
[[nodiscard]] std::optional<Encoding> encoding_of_meta(
    const std::function<std::string_view(std::string_view)>& attr);

// Ordre de décision, et il est celui de la norme :
//   1. BOM  ->  gagne toujours, MÊME contre un <meta charset> contraire
//   2. l'étiquette du transport (`resp.charset` : paramètre data:, ou le BOM
//      déjà écrit par le chargeur pour un fichier local)
//   3. <meta charset=…> ou <meta http-equiv content-type> dans les
//      kSniffBytes premiers octets
//   4. le défaut, UTF-8 -- DÉVIATION DÉCLARÉE (la norme dit « selon la
//      locale », donc windows-1252 en fr ; voir le cas
//      web_text_decide_defaults_to_utf8_and_that_is_a_declared_deviation)
[[nodiscard]] Encoding decide(std::string_view head, std::string_view transport_label);

}  // namespace sshos::web::text
