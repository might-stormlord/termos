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
// ⚠️ IL MANQUE `touch()` À CETTE TÂCHE, ET C'EST DÉLIBÉRÉ : la marque de
// saleté est la TÂCHE 7, avec son oracle scolaire (O4). La phrase « chaque
// méthode se termine par touch() : c'est parce qu'il n'y a qu'une porte qu'on
// ne peut pas en oublier une » sera vraie à la tâche 7 ; elle ne l'est pas
// encore, et l'écrire ici serait mentir. ⚠️ LA TÂCHE 7 DOIT REVENIR SUR
// CHACUNE DES ONZE MÉTHODES DE CE FICHIER.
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
  // ⚠️ CES DEUX-LÀ SONT DES ORPHELINES DÉCLARÉES, ET LE CORPS DE LA TÂCHE 2 NE
  // LES LISTAIT PAS : `tools/atteignabilite.py` les sort toutes deux. Leur
  // écrivain est le TOKENISEUR, qui ne produit ni `CommentToken` ni
  // `DoctypeToken` avant la TÂCHE 5 -- l'état BogusComment AVALE `<!--x-->` et
  // `<!DOCTYPE html>` sans émettre de jeton. Leur appelant de production est
  // donc `TreeBuilder::on(const CommentToken&)` et
  // `TreeBuilder::on(const DoctypeToken&)`, TÂCHE 6. Elles sont livrées ici et
  // pas là-bas parce que le §8.3 fixe les QUATRE verbes de création d'un seul
  // tenant : les ajouter un par un ferait de la porte une interface qui bouge.
  // CE COMMENTAIRE DOIT ÊTRE RETIRÉ à la tâche 6.
  [[nodiscard]] NodeId create_comment(std::string_view data, SourceSpan span);
  [[nodiscard]] NodeId create_doctype(std::string_view name, std::string_view public_id,
                                      std::string_view system_id, SourceSpan span);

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
  // ⚠️ ORPHELINE DÉCLARÉE : son appelant de production est le REDÉMARRAGE
  // D'ENCODAGE, tâche 3 (via clear_children). CE COMMENTAIRE DOIT ÊTRE RETIRÉ
  // à la tâche 3.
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

  // ⚠️ ORPHELINE DÉCLARÉE N° 5 DU §15.1, ET ELLE EST EN CHAÎNE : son appelant
  // est DomHost::set_property(n, "textContent"), lui-même éteint jusqu'au J3.
  // Le constructeur d'arbre n'utilise qu'append_data(). Sans elle, DomHost
  // n'aura AUCUNE propriété écrivable, `NotWritable` ne sera jamais rendu, et
  // la propriété fuzzée n° 2 d'O5 ne discriminera plus rien. CE COMMENTAIRE
  // DOIT ÊTRE RETIRÉ à la tâche 10.
  [[nodiscard]] bool set_data(NodeId node, std::string_view data, SourceSpan span);

  // ---- DESTRUCTION EN MASSE, ÉCRITE EN TERMES DE remove().
  // ⚠️ ORPHELINE DÉCLARÉE : appelant de production à la tâche 3 (redémarrage
  // d'encodage, mut_.clear_children(doc_.root())). RETIRER CE COMMENTAIRE ALORS.
  void clear_children(NodeId parent);

  // ---- DESTRUCTION DÉFINITIVE : libère le créneau et INCRÉMENTE `gen` (en
  // sautant zéro). C'est elle, et elle seule, qui donne son sens à NodeId::gen.
  // ⚠️ ORPHELINE DÉCLARÉE N° 6 DU §15.1 : son appelant est le ramasse-miettes
  // de web/bind, J3. Sans elle, `gen` ne dépasse jamais 1 et le rejet de
  // poignée périmée n'est JAMAIS exercé -- le J3 découvrirait le pire mode
  // d'échec du DOM en production plutôt qu'au fuzz. CE COMMENTAIRE DOIT ÊTRE
  // RETIRÉ le jour où web/bind l'appelle.
  [[nodiscard]] bool destroy(NodeId node);

 private:
  [[nodiscard]] NodeId alloc(NodeKind k, SourceSpan span);
  void detach(NodeId child);
  void forget_id(NodeId n, const std::string& id);
  [[nodiscard]] bool is_ancestor_or_self(NodeId maybe_ancestor, NodeId n) const;

  Document& doc_;
};

}  // namespace sshos::web::dom
