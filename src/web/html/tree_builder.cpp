#include "web/html/tree_builder.hpp"

#include <string>

#include "common/utf8.hpp"

namespace sshos::web::html {

void TreeBuilder::ensure_skeleton() {
  if (body_.valid()) return;
  // RÈGLE 1, DANS CET ORDRE. Aucun retour n'est examiné : au plafond de nœuds
  // create_* rend kNullNode, insert_before refuse, et tout devient une suite
  // de non-opérations -- l'analyse se termine PROPREMENT sur un document vide
  // au lieu de planter. C'est le contrat de la porte, pas une négligence.
  html_ = mut_.create_element("html", dom::SourceSpan{});
  (void)mut_.insert_before(root_, html_, dom::kNullNode);
  head_ = mut_.create_element("head", dom::SourceSpan{});
  (void)mut_.insert_before(html_, head_, dom::kNullNode);
  body_ = mut_.create_element("body", dom::SourceSpan{});
  (void)mut_.insert_before(html_, body_, dom::kNullNode);
  open_.assign({html_, body_});
  noms_.assign({std::string("html"), std::string("body")});
}

dom::NodeId TreeBuilder::current() const {
  return open_.empty() ? root_ : open_.back();
}

TreeBuilder::Action TreeBuilder::accept(const Token& t) {
  if (stopped_) return Action::Stop;

  if (const auto* s = std::get_if<StartTagToken>(&t)) {
    ensure_skeleton();
    text_ = dom::kNullNode;

    // §6, LE <meta charset> TARDIF. `s->offset` est un décalage dans le flux
    // DÉCODÉ (§7.6) ; en-dessous de kSniffBytes, text::decide() a déjà lu ce
    // même <meta> avant même que ce jeton n'existe, donc rien à signaler ici.
    if (s->name == "meta" && s->offset >= text::kSniffBytes && !discovered_) {
      discovered_ = text::encoding_of_meta([s](std::string_view n) -> std::string_view {
        for (const Attribute& a : s->attrs) {
          if (a.name == n) return a.value;
        }
        return {};
      });
    }

    // LES TROIS ÉLÉMENTS DE STRUCTURE NE SE DÉDOUBLENT PAS : la balise
    // explicite désigne l'élément DÉJÀ synthétisé, et ses attributs s'y
    // posent. Sans cette branche, `<html><body>` produirait deux <html>
    // imbriqués et Document::body() désignerait le mauvais.
    if (s->name == "html" || s->name == "head" || s->name == "body") {
      const dom::NodeId cible = (s->name == "html") ? html_ : (s->name == "head" ? head_ : body_);
      for (const Attribute& a : s->attrs) (void)mut_.set_attr(cible, a.name, a.value);
      open_.assign({html_});
      noms_.assign({std::string("html")});
      if (s->name != "html") {
        open_.push_back(cible);
        noms_.push_back(s->name);
      }
      return Action::Continue;
    }
    const dom::NodeId e = mut_.create_element(s->name, dom::SourceSpan{s->offset, s->end});
    for (const Attribute& a : s->attrs) (void)mut_.set_attr(e, a.name, a.value);
    (void)mut_.insert_before(current(), e, dom::kNullNode);
    // ⚠️ EMPILÉ MÊME SI L'INSERTION A ÉCHOUÉ : la pile doit rester le miroir
    // du BALISAGE, sinon la balise fermante correspondante dépilerait un
    // élément qui n'est pas le sien. Un nœud mort dans la pile est traité par
    // current() -- insert_before le refusera, et c'est tout.
    open_.push_back(e);
    noms_.push_back(s->name);
    return Action::Continue;
  }

  if (const auto* e = std::get_if<EndTagToken>(&t)) {
    text_ = dom::kNullNode;
    if (e->name == "html") {
      // ⚠️ LE J2 S'ARRÊTE À `</html>`, ET LA NORME NON : elle continue
      // d'insérer dans le corps (mode « after after body »). Ce raccourci
      // disparaît avec les 23 modes d'insertion, au J5a. Écrit ici pour que
      // personne ne croie que c'est le comportement conforme.
      stopped_ = true;
      return Action::Stop;
    }
    if (e->name == "head" || e->name == "body") {
      ensure_skeleton();
      return Action::Continue;
    }
    // RÈGLE 4, MOITIÉ HAUTE : sans ouvrante correspondante, JETÉE SANS BRUIT.
    // La boucle s'arrête AU-DESSUS des indices 0 et 1 (<html> et <body>/<head>)
    // : ni l'un ni l'autre ne se dépile par une balise fermante ordinaire,
    // sans quoi la suite du document s'insérerait sous le Document lui-même.
    for (size_t i = open_.size(); i-- > 2;) {
      if (noms_[i] == e->name) {
        open_.resize(i);
        noms_.resize(i);
        break;
      }
    }
    return Action::Continue;
  }

  if (const auto* c = std::get_if<CharacterToken>(&t)) {
    ensure_skeleton();
    const std::string octets = encode_utf8(c->ch);
    const dom::SourceSpan sp{c->offset, c->end};
    if (!text_.valid()) {
      text_ = mut_.create_text(octets, sp);
      (void)mut_.insert_before(current(), text_, dom::kNullNode);
    } else {
      (void)mut_.append_data(text_, octets, sp);
    }
    return Action::Continue;
  }

  // EofToken -- RÈGLE 6 : tout est dépilé, AUCUN nœud n'est jeté.
  open_.clear();
  noms_.clear();
  text_ = dom::kNullNode;
  return Action::Continue;
}

}  // namespace sshos::web::html
