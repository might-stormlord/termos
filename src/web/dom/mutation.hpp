#pragma once

#include <string>
#include <string_view>

#include "web/dom/document.hpp"
#include "web/dom/node.hpp"

namespace sshos::web::dom {

// LA PORTE UNIQUE DU DOM. Le constructeur d'arbre de web/html (J2) et web/bind
// (J3) n'ont AUCUN autre verbe.
// NI COPIABLE NI DÉPLAÇABLE : une seconde Mutation ne serait pas FAUSSE
// (l'état vit dans le Document), mais elle rendrait impossible de dire, en
// lisant un constructeur, QUI a le droit d'écrire.
//
// ⚠️ CHAQUE VERBE QUI CHANGE L'ARBRE SE TERMINE PAR touch() (TÂCHE 7, §9) :
// c'est PARCE QU'IL N'Y A QU'UNE PORTE qu'on ne peut pas en oublier une --
// aucune marque de saleté ne peut naître ailleurs que dans ce fichier.
// `clear_children()` n'a rien à ajouter : il délègue à remove(), qui
// touche déjà.
class Mutation {
 public:
  explicit Mutation(Document& doc) : doc_(doc) {}
  Mutation(const Mutation&) = delete;
  Mutation& operator=(const Mutation&) = delete;

  // ---- CRÉATION. Nœud DÉTACHÉ. Rendent kNullNode si kMaxNodes est atteint :
  // JAMAIS une exception, JAMAIS un abort. Le moteur digère des octets venus
  // d'Internet ; une limite de ressource est un REFUS, pas une mort.
  [[nodiscard]] NodeId create_element(std::string_view local_name, SourceSpan span);
  [[nodiscard]] NodeId create_text(std::string_view data, SourceSpan span);
  // ⚠️ ORPHELINE DÉCLARÉE DE PRODUCTION, MAIS EXERCÉE PAR UN CAS. Le tokeniseur
  // de cette tâche ne produit pas de `CommentToken` -- l'état BogusComment
  // avale `<!--x-->` --, donc `TreeBuilder` ne l'appelle pas ; son appelant de
  // production est `TreeBuilder::on(const CommentToken&)`, TÂCHE 6. Elle reste
  // livrée, à la différence du groupe doctype qui a été coupé (constat I4 de la
  // revue), parce qu'elle N'EST PAS FERMÉE SUR ELLE-MÊME : elle est le seul
  // producteur de `NodeKind::Comment`, et la branche `Comment` d'`append_data()`
  // est un comportement RÉEL qu'un cas fige -- son mutant est TUÉ.
  // ⚠️ ET LA JUSTIFICATION EST CORRIGÉE : j'avais d'abord invoqué AUSSI le saut
  // des nœuds Comment dans `ReadingModeBuilder::gather()`. C'était FAUX -- son
  // mutant SURVIT, parce que ce saut est redondant avec le `if (*k != Text)`
  // trois lignes plus bas, qui écarte déjà tout ce qui n'est ni Element ni
  // Text. Seule la branche d'`append_data()` porte l'argument. Un raisonnement
  // faux qui aboutit à la bonne conclusion se retourne contre le lecteur
  // suivant, donc il est réécrit plutôt que laissé.
  // CE COMMENTAIRE DOIT ÊTRE RETIRÉ à la tâche 6.
  [[nodiscard]] NodeId create_comment(std::string_view data, SourceSpan span);

  // ---- LE DOCTYPE, RECRÉÉ PAR CETTE TÂCHE AVEC UN CINQUIÈME PARAMÈTRE.
  // ⚠️ DIVERGENCE DÉCLARÉE avec le §8.3, qui en écrit quatre. Sans
  // `force_quirks`, `DoctypeToken::force_quirks` -- produit par SEPT
  // transitions du tokeniseur (tâche 5) -- n'aurait aucun chemin jusqu'au
  // DOM, et `Document::force_quirks()` serait un lecteur de mémoire que rien
  // ne remplit : le §15.1 n° 11 juge ça pire qu'une méthode sans appelant.
  // UN SEUL APPELANT : `TreeBuilder::on(const DoctypeToken&)`, tâche 6.
  [[nodiscard]] NodeId create_doctype(std::string_view name, std::string_view public_id,
                                      std::string_view system_id, bool force_quirks,
                                      SourceSpan span);

  // ---- STRUCTURE : UNE SEULE PRIMITIVE D'INSERTION, et c'est délibéré.
  // appendChild, insertBefore et replaceChild du DOM sont TOUTES celle-ci ;
  // `before == kNullNode` = en dernier.
  //
  // Rend FAUX, sans rien faire, sur : poignée morte (kNullNode compris),
  // `child` ancêtre de `parent` ou `parent` lui-même, `before` qui n'est pas
  // enfant de `parent`, `parent` ni Document ni Element. Détache d'abord
  // `child` de son parent actuel s'il en a un.
  //
  // ⚠️ LE REFUS DE kNullNode N'EST PAS DE LA DÉFENSE, C'EST LE CONTRAT. Le
  // constructeur d'arbre ne teste PAS les retours de create_*() : il enchaîne.
  // Au plafond de nœuds, create_element() rend kNullNode, insert_before() le
  // refuse, et tout le sous-arbre qui en dépend devient une suite de
  // non-opérations -- l'analyse se termine PROPREMENT sur un document TRONQUÉ
  // au lieu de planter.
  [[nodiscard]] bool insert_before(NodeId parent, NodeId child, NodeId before);

  // DÉTACHE. Le nœud et son sous-arbre restent VIVANTS (poignées valides) tant
  // qu'ils sont référencés -- c'est la sémantique du DOM.
  // APPELANT DE PRODUCTION : clear_children(), ci-dessous, en boucle sur
  // chaque enfant -- lui-même appelé par HtmlPage::maybe_restart_encoding()
  // (tâche 3) quand un <meta charset> tardif contredit le décodeur courant.
  [[nodiscard]] bool remove(NodeId child);

  // ---- ATTRIBUTS. Écrase si le nom existe, ajoute sinon, ORDRE D'INSERTION
  // CONSERVÉ. SEUL ÉCRIVAIN de la table d'identifiants (element_by_id) :
  // premier arrivé gagne, ce qui, en analyse par ajout seul, EST l'ordre
  // d'arbre.
  [[nodiscard]] bool set_attr(NodeId elem, std::string_view name, std::string_view value);

  // ---- TEXTE. LE CAS CHAUD DU TOKENISEUR : les caractères arrivent UN PAR
  // JETON et le constructeur d'arbre les colle au dernier nœud Text plutôt que
  // d'en créer un par point de code. `span.end` est ÉTENDU -- c'est ce qui
  // garde text_in_range() exact sur un texte produit par mille jetons.
  [[nodiscard]] bool append_data(NodeId text_node, std::string_view data, SourceSpan span);

  // APPELANT DE PRODUCTION EN CHAÎNE (tâche 10) : DomHost::set_property(n,
  // "textContent") sur un nœud Text/Comment, lui-même éteint jusqu'au J3 --
  // c'est le SEUL appelant de ce verbe au J2 (host.cpp), et c'est ce qui
  // donne son cas à la propriété fuzzée n° 2 d'O5 (« un lecteur branché sans
  // écrivain se signale, et NotWritable a un producteur réel »).
  [[nodiscard]] bool set_data(NodeId node, std::string_view data, SourceSpan span);

  // ---- DESTRUCTION EN MASSE, ÉCRITE EN TERMES DE remove().
  // APPELANT DE PRODUCTION : HtmlPage::maybe_restart_encoding() (tâche 3),
  // `mut_.clear_children(doc_.root())` -- le redémarrage d'encodage vide
  // l'arbre avant de rejouer l'analyse sous le bon décodeur.
  void clear_children(NodeId parent);

  // ---- DESTRUCTION DÉFINITIVE : libère le créneau et INCRÉMENTE `gen` (en
  // sautant zéro). C'est elle, et elle seule, qui donne son sens à NodeId::gen.
  //
  // ⚠️ ORPHELINE DE PRODUCTION PARTIELLEMENT LEVÉE (tâche 10), ET DIVERGENCE
  // DÉCLARÉE PAR RAPPORT À CE QU'ANNONÇAIT CE PARAGRAPHE : le brief de la
  // tâche 10 posait `DomHost::set_property(n, "textContent")` sur un
  // Element en termes de `clear_children()`, qui ne fait que DÉTACHER
  // (contrat de remove(), ci-dessus, vérifié par
  // web_dom_a_move_stops_early_at_the_common_ancestor) -- les anciens
  // enfants restaient des poignées VIVANTES, orphelines, et
  // web_host_setting_then_getting_gives_the_value_back
  // (tests/test_web_host.cpp), qui vérifie `CHECK(!a.doc.alive(a.b))`
  // après un remplacement de textContent, échouait. `host.cpp` appelle
  // donc CE VERBE, un par ancien enfant DIRECT, pour de vrai. Son appelant
  // de PRODUCTION reste le ramasse-miettes de web/bind, J3 -- `DomHost`
  // lui-même n'a encore aucun appelant de production, exactement comme
  // set_data() ci-dessus -- mais `gen` dépasse désormais 1 par un chemin
  // EXERCÉ PAR UN TEST DE CE MODULE, pas seulement par les cas de poignée
  // périmée qui appelaient déjà ce verbe directement. CE PARAGRAPHE DOIT
  // ÊTRE RETIRÉ le jour où web/bind (ou HtmlPage) donne à DomHost lui-même
  // un appelant de production.
  [[nodiscard]] bool destroy(NodeId node);

  // ---- LE SEUL LECTEUR DE LA PORTE, ET IL A UN SEUL APPELANT.
  // ⚠️ DIVERGENCE DÉCLARÉE avec le §8.3, qui n'en liste aucun.
  // `TreeBuilder::revalidate_open_elements()` doit dépiler les poignées
  // MORTES, et le constructeur d'arbre NE TIENT PAS DE `Document` -- le §7.4
  // le lui interdit, c'est ce qui rend « web/dom ne connaît pas web/html »
  // structurel. Une ligne, un appelant, nommé ici. Ce n'est PAS un verbe :
  // la promesse « Mutation est la seule porte d'ÉCRITURE » tient telle
  // quelle.
  [[nodiscard]] bool alive(NodeId n) const { return doc_.alive(n); }

 private:
  [[nodiscard]] NodeId alloc(NodeKind k, SourceSpan span);
  void detach(NodeId child);
  void forget_id(NodeId n, const std::string& id);
  [[nodiscard]] bool is_ancestor_or_self(NodeId maybe_ancestor, NodeId n) const;

  // LE SEUL ÉCRIVAIN DE LA MARQUE, et il n'y a qu'un point. §9.
  //
  // ⚠️ `rev` EST UN PARAMÈTRE, ET C'EST CE QUI DONNE À L'ARRÊT ANTICIPÉ SON
  // SEUL PRODUCTEUR. Le §9 de la spec écrit `const uint64_t rev =
  // ++doc_.revision_;` DANS ce corps ; avec l'incrément ici, `rev` serait un
  // maximum FRAIS, aucun `subtree` existant ne pourrait lui être >=, et le
  // `break` ne s'exécuterait JAMAIS -- du code mort dans le corps chaud du
  // DOM. La prose du même §9 dit la chose qui le rend vivant : « revision_
  // s'incrémente PAR MUTATION [...] l'arrêt anticipé ne se déclenche qu'à
  // l'intérieur d'une mutation qui touche DEUX parents (un déplacement) ».
  // C'est la prose qui a raison contre le bloc de code. L'incrément vit donc
  // dans chaque verbe public, une fois, APRÈS validation.
  // Cas : web_dom_a_move_stops_early_at_the_common_ancestor
  void touch(NodeId n, uint64_t rev);

  Document& doc_;
};

}  // namespace sshos::web::dom
