#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "web/dom/mutation.hpp"
#include "web/dom/node.hpp"
#include "web/html/tokenizer.hpp"
#include "web/text/sniff.hpp"

namespace sshos::web::html {

// ⚠️ IL REÇOIT UNE `Mutation`, PAS UN `Document`. C'est ce qui rend « web/dom
// ne connaît pas web/html » STRUCTUREL : le constructeur d'arbre n'a
// littéralement pas d'autre verbe à sa disposition que ceux que JavaScript
// aura au J3.
//
// ⚠️ CE CONSTRUCTEUR D'ARBRE EST ÉCRIT POUR ÊTRE REMPLACÉ, PAS ÉTENDU. Il n'a
// NI les 23 modes d'insertion, NI l'algorithme d'adoption, NI la liste
// d'éléments de mise en forme actifs, NI le foster parenting (décision 1) :
// ceux-là arrivent au J5a, avec de vraies pages. Il ne parle au DOM que par
// Mutation et au tokeniseur que par les jetons. SI CETTE RÉÉCRITURE TOUCHE
// Document, Mutation, InputStream OU HostObject, C'EST QUE LA COUTURE ÉTAIT
// MAUVAISE.
//
// ⚠️ ET DE SES SIX RÈGLES DE RÉCUPÉRATION, CETTE TÂCHE N'EN ÉCRIT QUE TROIS :
// la 1 (synthèse de html/head/body), la 4 haute (balise fermante orpheline
// jetée) et la 6 (dépilement à EOF). Les éléments VIDES (règle 2), les
// AUTO-FERMETURES `<li>`/`<p>`/`<h1>` (règle 3), le dépilement jusqu'à un
// élément plus bas dans la pile (règle 4 basse) et le traitement documenté de
// l'élément inconnu (règle 5) sont la TÂCHE 6. Conséquence à connaître :
// **aucun élément vide dans les fixtures de cette tâche** -- un `<br>` ouvrirait
// et ne se refermerait jamais.
class TreeBuilder {
 public:
  TreeBuilder(dom::Mutation& mut, dom::NodeId document_root) : mut_(mut), root_(document_root) {}

  // ⚠️ DEUX VALEURS ICI, QUATRE AU JALON COMPLET. `SwitchTokenizer` arrive à la
  // tâche 6 (RAWTEXT sur <style>/<xmp>, RCDATA sur <title>/<textarea>) et
  // `RunScript` à la tâche 9. Les poser aujourd'hui donnerait deux branches
  // mortes chez leur unique consommateur (HtmlParser::pump) que rien ne
  // produirait -- et `-Wswitch -Werror` rendra leur ajout impossible à oublier
  // le jour venu. C'est le mécanisme, pas un raccourci.
  enum class Action : uint8_t {
    Continue,  // rien de particulier
    Stop,      // </html> traité : plus rien n'entre dans l'arbre
  };

  [[nodiscard]] Action accept(const Token& t);

  // <meta charset> DÉCOUVERT AU-DELÀ DU PRÉ-BALAYAGE de kSniffBytes (§6).
  // ⚠️ AU-DELÀ SEULEMENT, ET C'EST LA MOITIÉ DU CONTRAT : dans les
  // kSniffBytes, text::decide() l'a DÉJÀ lu et le décodeur est déjà le bon ;
  // le signaler ferait redémarrer le moteur pour arriver au même encodage --
  // une reconstruction complète de l'arbre, pour rien, sur chaque page
  // ordinaire, qui porte justement son <meta> en tête.
  // ⚠️ ET LE PREMIER GAGNE : deux <meta> tardifs contradictoires ne font pas
  // osciller cette valeur. La borne de terminaison vit tout de même chez
  // l'appelant (`HtmlPage::restarted_`), parce que c'est LUI qui boucle.
  [[nodiscard]] std::optional<text::Encoding> discovered_encoding() const {
    return discovered_;
  }

 private:
  void ensure_skeleton();
  [[nodiscard]] dom::NodeId current() const;

  dom::Mutation& mut_;
  dom::NodeId root_;
  dom::NodeId html_ = dom::kNullNode;
  dom::NodeId head_ = dom::kNullNode;
  dom::NodeId body_ = dom::kNullNode;
  std::vector<dom::NodeId> open_;
  // ⚠️ LE NOM DE CHAQUE ÉLÉMENT DE `open_`, MÊME INDICE, ET C'EST DÉLIBÉRÉ :
  // le constructeur d'arbre ne tient qu'une PORTE D'ÉCRITURE, jamais un
  // Document, donc il ne peut pas relire local_name(). Il tient donc SA PROPRE
  // pile -- exactement ce que dit le §8.4, et c'est ce qui permet de ne livrer
  // ni Document::attrs(), ni previous_sibling(), ni last_child().
  std::vector<std::string> noms_;
  dom::NodeId text_ = dom::kNullNode;  // le nœud Text ouvert, pour append_data
  bool stopped_ = false;
  std::optional<text::Encoding> discovered_;
};

}  // namespace sshos::web::html
