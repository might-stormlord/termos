// src/web/dom/host.cpp

#include "web/dom/host.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

#include "web/dom/mutation.hpp"

namespace sshos::web::dom {
namespace {

// LES CONSTANTES nodeType DU DOM, ÉCRITES UNE FOIS. Un `int` nu à cinq
// endroits finirait par diverger d'un endroit.
double node_type_of(NodeKind k) {
  switch (k) {
    case NodeKind::Element:      return 1.0;
    case NodeKind::Text:         return 3.0;
    case NodeKind::Comment:      return 8.0;
    case NodeKind::Document:     return 9.0;
    case NodeKind::DocumentType: return 10.0;
  }
  return 0.0;   // inatteignable : -Wswitch ferme l'énumération
}

std::string upper_ascii(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

// LE TEXTE D'UN SOUS-ARBRE, dans l'ordre du document.
//
// ⚠️ NE COLLECTE QUE LES DESCENDANTS Text, PAS LES Comment -- c'est la
// sémantique réelle de `Element.textContent` (les commentaires ne comptent
// pas), et c'est délibéré ici, PAS un oubli : aucun cas de
// tests/test_web_host.cpp ne construit de nœud Comment (l'Arbre de la
// tâche ne comporte que des Element et du Text), donc le seul autre
// comportement observable -- `textContent` LU SUR UN Comment lui-même,
// qui devrait rendre ses propres données -- N'A AUCUN CAS QUI LE
// DISCRIMINE. L'écrire quand même serait de la surface non exercée ;
// l'appelant de production qui l'exigerait (et le cas qui devrait
// l'accompagner) arrivent avec web/bind, J3.
// ⚠️ PILE EXPLICITE, JAMAIS LA PILE D'APPEL, et c'est une borne, pas un goût.
// Cette fonction était RÉCURSIVE : une trame par niveau d'imbrication, sans
// aucune borne en amont (Loader::kMaxFileBytes vaut 8 Mio, Document::kMaxNodes
// 2^20). Mesuré : `textContent` sur une chaîne de 100 000 éléments TUE le
// processus par SIGSEGV à -O2 ; 60 000 survit, et sous -O0+ASan les trames
// sont bien plus grosses -- le cas frère de web/paint documente 45 000 niveaux
// comme point de rupture pour gather(). C'est LE MÊME défaut, dans LE MÊME
// jalon, que celui pour lequel ce cas de web/paint existe ; celui-ci n'en
// avait aucun.
// ⚠️ ÉTEINT AU J2 (DomHost n'a pas de constructeur de production), vivant le
// jour où web/bind en construit un -- `document.body.textContent` est la
// première ligne que quiconque écrit.
void collect_text(const Document& d, NodeId n, std::string& out) {
  std::vector<NodeId> pile{n};
  while (!pile.empty()) {
    const NodeId cour = pile.back();
    pile.pop_back();
    if (d.kind(cour) == NodeKind::Text) {
      out += d.data(cour).value_or("");
      continue;
    }
    // ORDRE DU DOCUMENT : les enfants sont empilés À L'ENVERS pour être
    // dépilés dans l'ordre -- même motif que ReadingModeBuilder::block_owners().
    std::vector<NodeId> enfants;
    for (auto c = d.first_child(cour); c; c = d.next_sibling(*c)) enfants.push_back(*c);
    for (size_t i = enfants.size(); i > 0; --i) pile.push_back(enfants[i - 1]);
  }
}

const std::string* as_string(const HostValue& v) { return std::get_if<std::string>(&v); }

}  // namespace

DomHost::DomHost(Document& doc) : doc_(&doc) {}
void DomHost::set_write_hook(WriteHook h) { write_ = std::move(h); }

std::vector<std::string> DomHost::property_names(NodeId self) const {
  // UNE POIGNÉE MORTE N'ANNONCE RIEN : c'est ce qui rend l'équivalence
  // d'O5 VRAIE sur un nœud détruit -- « pour tout nom annoncé, Ok » est
  // vide, et les trois verbes rendent StaleHandle.
  if (!doc_->alive(self)) return {};
  return {"nodeType", "nodeName", "parentNode", "firstChild", "nextSibling", "textContent"};
}

std::vector<std::string> DomHost::method_names(NodeId self) const {
  if (!doc_->alive(self)) return {};
  const NodeKind k = doc_->kind(self).value_or(NodeKind::Comment);
  if (k == NodeKind::Document) return {"appendChild", "removeChild", "createElement", "write"};
  if (k == NodeKind::Element) return {"getAttribute", "setAttribute", "appendChild", "removeChild"};
  // ⚠️ VIDE, ET C'EST LA RÈGLE D'O5 QUI LE DÉCIDE : appendChild sur un
  // nœud Text échouerait TOUJOURS (insert_before refuse un parent qui
  // n'est ni Document ni Element). L'annoncer ferait échouer O5 à chaque
  // exécution ; l'annoncer sans le brancher serait pire.
  return {};
}

HostStatus DomHost::get_property(NodeId self, std::string_view name, HostValue& out) const {
  if (!doc_->alive(self)) return HostStatus::StaleHandle;
  const NodeKind k = *doc_->kind(self);

  // ⚠️ AUCUNE PRÉ-VÉRIFICATION D'APPARTENANCE À property_names() ICI, ET
  // C'EST DÉLIBÉRÉ. Router la lecture PAR la liste rendrait le second sens
  // d'O5 -- « branché et non annoncé ne passe pas » -- INFALSIFIABLE : le
  // cas ne pourrait plus jamais échouer, donc il ne prouverait plus rien.
  // Les deux sens restent vivants parce que les deux tables sont écrites
  // séparément et comparées par le fuzzeur.
  if (name == "nodeType") { out = HostValue{node_type_of(k)}; return HostStatus::Ok; }
  if (name == "nodeName") {
    if (k == NodeKind::Element) out = HostValue{upper_ascii(doc_->local_name(self).value_or(""))};
    else if (k == NodeKind::Text) out = HostValue{std::string("#text")};
    else if (k == NodeKind::Comment) out = HostValue{std::string("#comment")};
    else if (k == NodeKind::Document) out = HostValue{std::string("#document")};
    else out = HostValue{std::string(doc_->local_name(self).value_or(""))};
    return HostStatus::Ok;
  }
  if (name == "parentNode") {
    const auto p = doc_->parent(self);
    out = p ? HostValue{*p} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "firstChild") {
    const auto c = doc_->first_child(self);
    out = c ? HostValue{*c} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "nextSibling") {
    const auto s = doc_->next_sibling(self);
    out = s ? HostValue{*s} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "textContent") {
    if (k == NodeKind::DocumentType) { out = HostValue{HostNull{}}; return HostStatus::Ok; }
    std::string t;
    collect_text(*doc_, self, t);
    out = HostValue{std::move(t)};
    return HostStatus::Ok;
  }
  return HostStatus::NoSuchProperty;
}

HostStatus DomHost::set_property(NodeId self, std::string_view name, const HostValue& v) {
  if (!doc_->alive(self)) return HostStatus::StaleHandle;
  if (name == "nodeType" || name == "nodeName" || name == "parentNode" ||
      name == "firstChild" || name == "nextSibling") {
    return HostStatus::NotWritable;
  }
  if (name != "textContent") return HostStatus::NoSuchProperty;

  const std::string* s = as_string(v);
  if (s == nullptr) return HostStatus::WrongType;
  const NodeKind k = *doc_->kind(self);
  if (k == NodeKind::Document || k == NodeKind::DocumentType) return HostStatus::NotWritable;

  // UNE Mutation PAR APPEL (§8.4, n° 3) : JavaScript écrira, au J3,
  // littéralement par la même porte que le constructeur d'arbre. C'est
  // aussi ce qui rend vrai le grep de revue « exactement deux fichiers de
  // src/ construisent une dom::Mutation ».
  Mutation mut(*doc_);
  if (k == NodeKind::Text || k == NodeKind::Comment) {
    const SourceSpan sp = doc_->span(self).value_or(SourceSpan{});
    return mut.set_data(self, *s, sp) ? HostStatus::Ok : HostStatus::Throws;
  }

  // ⚠️ DIVERGENCE DÉCLARÉE AVEC LE PSEUDOCODE DU BRIEF (Étape 3), QUI
  // APPELAIT `mut.clear_children(self)` ICI. `clear_children()` DÉTACHE
  // SEULEMENT -- elle délègue à `Mutation::remove()`, dont le contrat
  // écrit noir sur blanc « le nœud et son sous-arbre restent VIVANTS »
  // (mutation.hpp), et `web_dom_a_move_stops_early_at_the_common_ancestor`
  // (tests/test_web_dom.cpp) VÉRIFIE DÉJÀ `CHECK(d.alive(p2))` juste après
  // un `clear_children()` -- c'est un contrat déjà établi, pas une
  // interprétation. Avec `clear_children()` seul, l'ancien <b> de l'Arbre
  // resterait une poignée VIVANTE, orpheline, et
  // `web_host_setting_then_getting_gives_the_value_back`
  // (tests/test_web_host.cpp) -- qui vérifie `CHECK(!a.doc.alive(a.b))`
  // après avoir remplacé le textContent de <p> -- ÉCHOUERAIT. La
  // sémantique DOM de « textContent = … » sur un Element est un
  // remplacement complet (« string replace all ») : les anciens enfants ne
  // doivent plus être des poignées valides, exactement comme le cas
  // l'exige. Ils sont donc détruits un par un, EN TERMES DE
  // `Mutation::destroy()` -- déjà exercée par les cas de poignée périmée
  // depuis la tâche 4, et dont `DomHost::set_property` devient ici un
  // second appelant, EN CHAÎNE comme `set_data()` ci-dessus : le sien
  // propre (`DomHost`) reste éteint jusqu'au J3, où `web/bind` le posera
  // pour de vrai.
  //
  // ⚠️ SEULS LES ENFANTS DIRECTS SONT DÉTRUITS, PAS RÉCURSIVEMENT : c'est
  // le contrat DE `destroy()` LUI-MÊME (mutation.cpp -- « LES ENFANTS
  // SURVIVENT, DÉTACHÉS » -- ses propres petits-enfants ne sont que
  // détachés, jamais détruits). Un `<b>` qui portait un enfant Text
  // laisserait ce Text vivant et orphelin après ce remplacement : la même
  // sémantique « référence gardée » que le reste du DOM, et le
  // nettoyage récursif d'un sous-arbre entièrement orphelin est
  // précisément le travail du ramasse-miettes de web/bind, J3 -- pas de
  // ce pont.
  for (;;) {
    const auto c = doc_->first_child(self);
    if (!c) break;
    if (!mut.destroy(*c)) break;   // ne jamais boucler sur un refus
  }

  if (s->empty()) return HostStatus::Ok;
  const NodeId t = mut.create_text(*s, doc_->span(self).value_or(SourceSpan{}));
  if (!t.valid()) return HostStatus::Throws;          // kMaxNodes : un REFUS, pas une mort
  return mut.insert_before(self, t, kNullNode) ? HostStatus::Ok : HostStatus::Throws;
}

HostStatus DomHost::call_method(NodeId self, std::string_view name,
                                const std::vector<HostValue>& args, HostValue& out) {
  if (!doc_->alive(self)) return HostStatus::StaleHandle;
  const NodeKind k = *doc_->kind(self);
  Mutation mut(*doc_);

  if (name == "getAttribute") {
    if (k != NodeKind::Element) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || as_string(args[0]) == nullptr) return HostStatus::WrongType;
    const auto a = doc_->attr(self, *as_string(args[0]));
    out = a ? HostValue{std::string(*a)} : HostValue{HostNull{}};
    return HostStatus::Ok;
  }
  if (name == "setAttribute") {
    if (k != NodeKind::Element) return HostStatus::NoSuchProperty;
    if (args.size() != 2 || as_string(args[0]) == nullptr || as_string(args[1]) == nullptr) {
      return HostStatus::WrongType;
    }
    if (!mut.set_attr(self, *as_string(args[0]), *as_string(args[1]))) return HostStatus::Throws;
    out = HostValue{HostUndefined{}};
    return HostStatus::Ok;
  }
  if (name == "appendChild") {
    if (k != NodeKind::Element && k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || !std::holds_alternative<NodeId>(args[0])) return HostStatus::WrongType;
    const NodeId c = std::get<NodeId>(args[0]);
    if (!doc_->alive(c)) return HostStatus::StaleHandle;
    // insert_before() REND FAUX sur un cycle, une poignée morte, un parent
    // impossible : c'est une exception DOM (HierarchyRequestError), donc
    // Throws -- jamais un silence.
    if (!mut.insert_before(self, c, kNullNode)) return HostStatus::Throws;
    out = HostValue{c};
    return HostStatus::Ok;
  }
  if (name == "removeChild") {
    if (k != NodeKind::Element && k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || !std::holds_alternative<NodeId>(args[0])) return HostStatus::WrongType;
    const NodeId c = std::get<NodeId>(args[0]);
    if (!doc_->alive(c)) return HostStatus::StaleHandle;
    if (doc_->parent(c) != std::optional<NodeId>(self)) return HostStatus::Throws;
    if (!mut.remove(c)) return HostStatus::Throws;
    out = HostValue{c};
    return HostStatus::Ok;
  }
  if (name == "createElement") {
    if (k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || as_string(args[0]) == nullptr) return HostStatus::WrongType;
    const NodeId e = mut.create_element(*as_string(args[0]), SourceSpan{});
    if (!e.valid()) return HostStatus::Throws;       // kMaxNodes atteint
    out = HostValue{e};
    return HostStatus::Ok;
  }
  if (name == "write") {
    if (k != NodeKind::Document) return HostStatus::NoSuchProperty;
    if (args.size() != 1 || as_string(args[0]) == nullptr) return HostStatus::WrongType;
    // ⚠️ SANS CROCHET, C'EST NOMMÉ : un document.write sans analyseur
    // derrière n'est pas une non-opération silencieuse.
    if (!write_) return HostStatus::Throws;
    const WriteOutcome o = write_(*as_string(args[0]));
    out = HostValue{HostUndefined{}};
    // ⚠️ NoInsertionPoint N'EST PAS UNE ERREUR : au J3 c'est ici que le
    // document.open() implicite s'insère, et rendre Throws obligerait le
    // J3 à le défaire dans chaque liaison écrite d'ici là.
    if (o == WriteOutcome::Quota) return HostStatus::Throws;
    return HostStatus::Ok;
  }
  return HostStatus::NoSuchProperty;
}

}  // namespace sshos::web::dom
