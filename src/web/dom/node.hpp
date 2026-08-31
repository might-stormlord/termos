#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace sshos::web::dom {

// UNE POIGNÉE, JAMAIS UN POINTEUR.
// ⚠️ LA GÉNÉRATION N'EST PAS UNE PRÉCAUTION D'ARÈNE, C'EST LA CONDITION DE
// document.write (J3). Pendant qu'un analyseur est suspendu, un script peut
// retirer un nœud que la pile d'éléments ouverts tient encore. Sans `gen`, une
// case recyclée rend une poignée VALIDE ET FAUSSE : l'analyseur reprend en
// insérant sous le mauvais parent. Ni le compilateur, ni ASan, ni un test ne le
// voient. Et l'ajouter au J3 change la TAILLE de NodeId et chaque comparaison
// dans web/dom, web/html, web/paint, web/bind : c'est une réécriture
// transverse, donc c'est livré maintenant.
// ⚠️ `gen` NE VAUT JAMAIS 0 SUR UN NŒUD VIVANT, et le rebouclage SAUTE zéro.
struct NodeId {
  uint32_t index = 0;
  uint32_t gen = 0;
  [[nodiscard]] constexpr bool valid() const { return gen != 0; }
  bool operator==(const NodeId&) const = default;
};

inline constexpr NodeId kNullNode{};

enum class NodeKind : uint8_t { Document, DocumentType, Element, Text, Comment };

struct Attr {
  std::string name, value;
};

// UNE ÉTENDUE DANS LA SOURCE, EN OCTETS DU FLUX DÉCODÉ.
// ⚠️ DEUX size_t NUS ET NON DEUX SourcePos (règle R-C2) : SourcePos vit dans
// web/engine/page.hpp, qui inclut web/wire/wire.hpp (page.hpp:11). Le nommer
// ici traînerait le protocole du fil dans l'arbre, et web/engine reviendrait en
// sens inverse -- un cycle d'en-têtes que couches.py ne cherche pas. C'est
// web/engine qui convertit, dans HtmlPage, en un seul endroit.
struct SourceSpan {
  size_t begin = 0;
  size_t end = 0;
  bool operator==(const SourceSpan&) const = default;
};

}  // namespace sshos::web::dom
