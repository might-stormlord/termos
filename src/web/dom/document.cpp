#include "web/dom/document.hpp"

#include <utility>

namespace sshos::web::dom {

Document::Document() : Document(Url{}) {}

Document::Document(Url base) : base_(std::move(base)) {
  // LE CRÉNEAU 0 EST LE NŒUD Document, ET IL EST VIVANT DÈS LA CONSTRUCTION :
  // sans lui, root() rendrait une poignée morte et le constructeur d'arbre
  // n'aurait aucun point d'accrochage. gen = 1, jamais 0.
  Slot s;
  s.kind = NodeKind::Document;
  s.gen = 1;
  s.alive = true;
  slots_.push_back(std::move(s));
  root_ = NodeId{0, 1};
  live_ = 1;
}

bool Document::alive(NodeId n) const {
  if (n.gen == 0 || n.index >= slots_.size()) return false;
  const Slot& s = slots_[n.index];
  return s.alive && s.gen == n.gen;
}

const Document::Slot* Document::at(NodeId n) const {
  return alive(n) ? &slots_[n.index] : nullptr;
}

Document::Slot* Document::at(NodeId n) {
  return alive(n) ? &slots_[n.index] : nullptr;
}

std::optional<NodeKind> Document::kind(NodeId n) const {
  const Slot* s = at(n);
  return s ? std::optional<NodeKind>(s->kind) : std::nullopt;
}

std::optional<NodeId> Document::parent(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr || !s->parent.valid()) return std::nullopt;
  return s->parent;
}

std::optional<NodeId> Document::first_child(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr || !s->first.valid()) return std::nullopt;
  return s->first;
}

std::optional<NodeId> Document::next_sibling(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr || !s->next.valid()) return std::nullopt;
  return s->next;
}

std::optional<std::string_view> Document::local_name(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr) return std::nullopt;
  return std::string_view(s->name);
}

std::optional<std::string_view> Document::data(NodeId n) const {
  const Slot* s = at(n);
  if (s == nullptr) return std::nullopt;
  return std::string_view(s->data);
}

std::optional<std::string_view> Document::attr(NodeId n, std::string_view name) const {
  const Slot* s = at(n);
  if (s == nullptr) return std::nullopt;
  for (const Attr& a : s->attrs) {
    if (a.name == name) return std::string_view(a.value);
  }
  return std::nullopt;
}

std::optional<SourceSpan> Document::span(NodeId n) const {
  const Slot* s = at(n);
  return s ? std::optional<SourceSpan>(s->span) : std::nullopt;
}

NodeId Document::child_named(NodeId parent, std::string_view name) const {
  const Slot* p = at(parent);
  if (p == nullptr) return kNullNode;
  for (NodeId c = p->first; c.valid(); c = slots_[c.index].next) {
    const Slot& s = slots_[c.index];
    if (s.kind == NodeKind::Element && s.name == name) return c;
  }
  return kNullNode;
}

NodeId Document::head() const { return child_named(child_named(root_, "html"), "head"); }
NodeId Document::body() const { return child_named(child_named(root_, "html"), "body"); }

// ⚠️ RÉSIDU DÉCLARÉ, ET IL EST PLUS LARGE QUE CE QUI ÉTAIT ÉCRIT. Le §15.1
// annonce « peut rendre kNullNode pour un élément vivant » (deux éléments qui
// partagent un `id`, le premier retiré : la table garde la clé morte). Il y a
// plus fort : `Mutation::set_attr()` enregistre l'`id` de N'IMPORTE QUEL
// élément, ATTACHÉ OU NON, et ce lecteur ne vérifie que `alive()`, jamais
// l'appartenance à l'arbre. Mesuré : un script qui fait
// `document.createElement('div')` puis `setAttribute('id','nav')` AVANT que
// l'analyseur n'atteigne le vrai `<div id=nav>` capture la clé -- premier
// arrivé gagne, `emplace` -- et `element_by_id("nav")` rend le DÉTACHÉ,
// DÉFINITIVEMENT. `HtmlPage::row_of_fragment()` défilerait alors vers un nœud
// hors de l'arbre.
// ÉTEINT AU J2 (aucun script ne s'exécute) ; atteignable au J3 par
// `document.write`. La forme qui ferme les deux moitiés est de vérifier
// l'attachement ici -- une remontée jusqu'à la racine, donc O(profondeur) sur
// un chemin appelé une fois par fragment, pas par rangée.
// ⚠️ RETIRER CE PARAGRAPHE le jour où l'appartenance est vérifiée.
NodeId Document::element_by_id(std::string_view id) const {
  const auto it = ids_.find(std::string(id));
  if (it == ids_.end() || !alive(it->second)) return kNullNode;
  return it->second;
}

std::string_view Document::title() const {
  const NodeId t = child_named(head(), "title");
  const Slot* s = at(t);
  if (s == nullptr) return {};
  for (NodeId c = s->first; c.valid(); c = slots_[c.index].next) {
    if (slots_[c.index].kind == NodeKind::Text) return std::string_view(slots_[c.index].data);
  }
  return {};
}

uint64_t Document::subtree_modified(NodeId n) const {
  if (!alive(n)) return 0;
  return slots_[n.index].subtree;
}

std::optional<NodeId> Document::doctype() const {
  if (!alive(doctype_)) return std::nullopt;
  return doctype_;
}

std::vector<std::string_view> Document::attr_names_for_tests(NodeId n) const {
  std::vector<std::string_view> out;
  const Slot* s = at(n);
  if (s == nullptr) return out;
  out.reserve(s->attrs.size());
  for (const Attr& a : s->attrs) out.push_back(a.name);
  return out;
}

}  // namespace sshos::web::dom
