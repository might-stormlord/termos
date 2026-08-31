#include "web/dom/mutation.hpp"

#include <string>

namespace sshos::web::dom {

NodeId Mutation::alloc(NodeKind k, SourceSpan span) {
  if (doc_.live_ >= Document::kMaxNodes) return kNullNode;

  uint32_t index = 0;
  if (!doc_.free_.empty()) {
    index = doc_.free_.back();
    doc_.free_.pop_back();
  } else {
    index = static_cast<uint32_t>(doc_.slots_.size());
    doc_.slots_.push_back(Document::Slot{});
  }

  Document::Slot& s = doc_.slots_[index];
  // ⚠️ LA GÉNÉRATION NE REPART PAS DE ZÉRO SUR UN CRÉNEAU RECYCLÉ : destroy()
  // l'a déjà incrémentée. Ici on remet seulement le reste à neuf, et on saute
  // zéro si le compteur a rebouclé -- une gen nulle rendrait valid() faux sur
  // un nœud VIVANT, c'est-à-dire un nœud invisible à tout le moteur.
  if (s.gen == 0) s.gen = 1;
  s.kind = k;
  s.alive = true;
  s.parent = s.first = s.last = s.prev = s.next = kNullNode;
  s.name.clear();
  s.data.clear();
  s.attrs.clear();
  s.span = span;
  ++doc_.live_;
  return NodeId{index, s.gen};
}

NodeId Mutation::create_element(std::string_view local_name, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Element, span);
  if (Document::Slot* s = doc_.at(n)) s->name.assign(local_name);
  return n;
}

NodeId Mutation::create_text(std::string_view data, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Text, span);
  if (Document::Slot* s = doc_.at(n)) s->data.assign(data);
  return n;
}

NodeId Mutation::create_comment(std::string_view data, SourceSpan span) {
  const NodeId n = alloc(NodeKind::Comment, span);
  if (Document::Slot* s = doc_.at(n)) s->data.assign(data);
  return n;
}

NodeId Mutation::create_doctype(std::string_view name, std::string_view public_id,
                                std::string_view system_id, SourceSpan span) {
  const NodeId n = alloc(NodeKind::DocumentType, span);
  Document::Slot* s = doc_.at(n);
  if (s == nullptr) return n;
  s->name.assign(name);
  // LE DOCTYPE EST UNIQUE DANS UN DOCUMENT : le premier posé gagne, comme la
  // table d'identifiants. Les deux identifiants exotiques vivent SUR LE
  // DOCUMENT et non dans le créneau : deux std::string par nœud pour un nœud
  // par document seraient 16 Mio au plafond, pour rien.
  if (!doc_.alive(doc_.doctype_)) {
    doc_.doctype_ = n;
    doc_.doctype_public_.assign(public_id);
    doc_.doctype_system_.assign(system_id);
  }
  return n;
}

bool Mutation::is_ancestor_or_self(NodeId maybe_ancestor, NodeId n) const {
  for (NodeId a = n; a.valid(); a = doc_.slots_[a.index].parent) {
    if (a == maybe_ancestor) return true;
  }
  return false;
}

void Mutation::detach(NodeId child) {
  Document::Slot* c = doc_.at(child);
  if (c == nullptr || !c->parent.valid()) return;
  Document::Slot* p = doc_.at(c->parent);
  if (p == nullptr) {
    c->parent = kNullNode;
    return;
  }
  if (c->prev.valid()) {
    doc_.slots_[c->prev.index].next = c->next;
  } else {
    p->first = c->next;
  }
  if (c->next.valid()) {
    doc_.slots_[c->next.index].prev = c->prev;
  } else {
    p->last = c->prev;
  }
  c->prev = c->next = c->parent = kNullNode;
}

bool Mutation::insert_before(NodeId parent, NodeId child, NodeId before) {
  if (!doc_.alive(parent) || !doc_.alive(child)) return false;
  const NodeKind pk = doc_.slots_[parent.index].kind;
  if (pk != NodeKind::Document && pk != NodeKind::Element) return false;
  // LE CYCLE : `child` ancêtre de `parent`, ou `parent` lui-même.
  if (is_ancestor_or_self(child, parent)) return false;
  if (before.valid()) {
    if (!doc_.alive(before) || doc_.slots_[before.index].parent != parent) return false;
  }

  detach(child);
  Document::Slot& c = doc_.slots_[child.index];
  Document::Slot& p = doc_.slots_[parent.index];
  c.parent = parent;
  if (before.valid()) {
    Document::Slot& b = doc_.slots_[before.index];
    c.prev = b.prev;
    c.next = before;
    if (b.prev.valid()) {
      doc_.slots_[b.prev.index].next = child;
    } else {
      p.first = child;
    }
    b.prev = child;
  } else {
    c.prev = p.last;
    c.next = kNullNode;
    if (p.last.valid()) {
      doc_.slots_[p.last.index].next = child;
    } else {
      p.first = child;
    }
    p.last = child;
  }
  return true;
}

bool Mutation::remove(NodeId child) {
  if (!doc_.alive(child)) return false;
  if (!doc_.slots_[child.index].parent.valid()) return false;
  detach(child);
  return true;
}

bool Mutation::set_attr(NodeId elem, std::string_view name, std::string_view value) {
  Document::Slot* s = doc_.at(elem);
  if (s == nullptr || s->kind != NodeKind::Element) return false;
  bool ecrase = false;
  for (Attr& a : s->attrs) {
    if (a.name == name) {
      a.value.assign(value);
      ecrase = true;
      break;
    }
  }
  if (!ecrase) s->attrs.push_back(Attr{std::string(name), std::string(value)});
  // PREMIER ARRIVÉ GAGNE : en analyse par ajout seul, c'est l'ordre d'arbre.
  if (name == "id") doc_.ids_.emplace(std::string(value), elem);
  return true;
}

bool Mutation::append_data(NodeId text_node, std::string_view data, SourceSpan span) {
  Document::Slot* s = doc_.at(text_node);
  if (s == nullptr) return false;
  if (s->kind != NodeKind::Text && s->kind != NodeKind::Comment) return false;
  s->data.append(data);
  // L'ÉTENDUE S'ÉTEND, elle ne se remplace pas : c'est ce qui garde
  // text_in_range() exact sur un texte produit par mille jetons.
  if (s->data.size() == data.size()) s->span.begin = span.begin;
  if (span.end > s->span.end) s->span.end = span.end;
  return true;
}

bool Mutation::set_data(NodeId node, std::string_view data, SourceSpan span) {
  Document::Slot* s = doc_.at(node);
  if (s == nullptr) return false;
  if (s->kind != NodeKind::Text && s->kind != NodeKind::Comment) return false;
  s->data.assign(data);
  s->span = span;
  return true;
}

void Mutation::clear_children(NodeId parent) {
  const Document::Slot* p = doc_.at(parent);
  if (p == nullptr) return;
  while (true) {
    const Document::Slot* q = doc_.at(parent);
    if (q == nullptr || !q->first.valid()) return;
    if (!remove(q->first)) return;  // ne jamais boucler sur un refus
  }
}

bool Mutation::destroy(NodeId node) {
  if (!doc_.alive(node)) return false;
  if (node == doc_.root_) return false;  // le Document lui-même ne se détruit pas
  detach(node);
  Document::Slot& s = doc_.slots_[node.index];
  // LES ENFANTS SURVIVENT, DÉTACHÉS : c'est la sémantique du DOM, et c'est ce
  // qui permettra au J3 qu'un script garde une référence sur un sous-arbre
  // dont le parent vient de disparaître.
  while (s.first.valid()) detach(s.first);
  for (const Attr& a : s.attrs) {
    if (a.name == "id") {
      const auto it = doc_.ids_.find(a.value);
      if (it != doc_.ids_.end() && it->second == node) doc_.ids_.erase(it);
    }
  }
  s.alive = false;
  s.name.clear();
  s.data.clear();
  s.attrs.clear();
  // LE REBOUCLAGE SAUTE ZÉRO : une gen nulle rendrait valid() faux sur un nœud
  // vivant, donc invisible à tout le moteur.
  ++s.gen;
  if (s.gen == 0) s.gen = 1;
  doc_.free_.push_back(node.index);
  --doc_.live_;
  return true;
}

}  // namespace sshos::web::dom
