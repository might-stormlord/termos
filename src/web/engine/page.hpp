#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/url/url.hpp"
#include "web/wire/wire.hpp"

namespace sshos::web {

// Une position dans le TEXTE SOURCE, jamais dans la grille.
struct SourcePos { size_t offset = 0; };

// Le contrat que toute page rendra : celle-ci, puis le document HTML au J2.
class Page {
 public:
  virtual ~Page() = default;

  // Recalcule la mise en page pour cette largeur.
  //
  // INTERRUPTIBLE DÈS SA PREMIÈRE LIGNE DE CODE, et la granularité est
  // celle du GLYPHE, pas celle de la ligne de texte : un document d'une
  // seule ligne très longue -- un fichier minifié, une ligne de journal
  // énorme -- est un cas parfaitement ordinaire, et il ne doit pas rendre
  // la mise en page ininterruptible. Interrupt::poll() est conçu pour être
  // gratuit dans un corps chaud (une consultation sur kPollInterval), donc
  // la boucle de repli l'appelle elle aussi. Voir Interrupt.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : `RendererCore::run()` l'appelle
  // dès qu'une page vient de charger (Loader::poll -> PlainTextPage ->
  // layout()) et à chaque fois que la largeur du viewport change.
  //
  // ⚠️ ET `tools/balayage.py` NE SIGNALE PAS celle-ci, contrairement aux
  // quatre autres de ce fichier -- c'est pourquoi elle a failli rester
  // sans paragraphe. L'outil indexe par nom NU, sans portée (`decls[name]`
  // est un dictionnaire à clé unique), et cinq `layout()` d'AUTRES classes
  // (Panel, Menu, Help, Modal, Band) ont, elles, des appelants de
  // production : le nom `layout` ressort donc avec src=5 et ne devient
  // jamais candidat. Le balayage est aveugle à toute méthode sans appelant
  // dont un HOMONYME est appelé ailleurs dans src/. Signalé au rapport de
  // la tâche 7 ; l'outil n'a PAS été touché ici.
  // ⚠️ ELLE REND `Halt` DEPUIS LE J2, ET LE `[[nodiscard]]` N'EST PAS
  // DÉCORATIF : une valeur de retour IGNORÉE est indiscernable d'une valeur
  // de retour ABSENTE, et c'est exactement ainsi que le défaut s'était
  // perdu. Elle ne doit jamais être `(void)`-ée -- y compris dans les cas
  // de tests, où chacun des 29 sites d'appel de tests/test_web_page.cpp est
  // devenu une assertion.
  [[nodiscard]] virtual Halt layout(uint16_t cols, Interrupt& in) = 0;

  // Peint la fenêtre [scroll, scroll + rows) dans la grille. NE RELAYOUTE
  // JAMAIS : c'est la propriété qui rend le défilement fluide.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : `compose()`, dans
  // web/renderer/renderer.cpp -- RendererCore connaît désormais Page.
  //
  // ⚠️ `scroll` EST UN uint32_t, COMME height() ET COMME TabState::scroll --
  // JAMAIS un uint16_t (revue finale du jalon 1, C1 de la tranche 2). Il
  // l'a été, et `compose()` y versait `st.scroll` sans conversion
  // explicite : au-delà de la rangée 65 535, la vue REBOUCLAIT EN HAUT DU
  // DOCUMENT, en silence, sur une grille par ailleurs parfaitement valide.
  // `-Wall -Wextra -Wpedantic -Werror` ne voit pas ce rétrécissement-là
  // (`-Wconversion` n'est pas activé sur ce dépôt, et ne peut pas l'être),
  // donc rien d'autre qu'un cas de test ne le rattrape :
  // web_page_paints_the_right_rows_past_the_sixteen_bit_boundary.
  virtual void paint(Grid& out, uint32_t scroll, uint16_t rows) const = 0;

  // Nombre total de rangées après mise en page -- ce dont la barre de
  // défilement a besoin.
  //
  // APPELANT DE PRODUCTION (tâche 9 bis) : la borne de défilement de
  // `RendererCore` (voir web/renderer/renderer.cpp) ; la barre de
  // défilement elle-même viendra s'y ajouter plus tard.
  [[nodiscard]] virtual uint32_t height() const = 0;

  // LE TEXTE SOURCE d'une plage, JAMAIS la grille (§12). Sur un îlot pixel
  // la grille rendrait un mur de ▀, et sur un « é » décomposé elle rendrait
  // « e » tout court.
  //
  // ORPHELINE DÉCLARÉE, ET DÉLIBÉRÉE (tâche 7) : aucun appelant de
  // production aujourd'hui -- rien ne copie de texte au J1, et le premier
  // appelant (la sélection) arrive au plus tôt au jalon 4. L'argument
  // FAIBLE serait « le §17.2 a tranché que le bureau possède la
  // sélection » : un accesseur de lecture peut toujours s'ajouter plus
  // tard, donc cela ne justifie rien. L'argument qui tient est
  // STRUCTUREL : la seule façon d'implémenter cette méthode (et
  // source_at(), juste en dessous) est que la mise en page CONSERVE la
  // correspondance entre chaque rangée produite et l'offset source dont
  // elle vient. Sans elles, un implémentateur ne garderait que les lignes
  // repliées et jetterait les offsets -- et cette correspondance-là ne se
  // reconstitue pas après coup depuis une grille de cellules. Ces deux
  // méthodes ne sont donc pas de l'anticipation : elles sont la
  // CONTRAINTE qui force la structure de données à être la bonne.
  //
  // ET CE QUE LEURS CAS NE PROUVENT PAS : un test qui appelle la méthode
  // lui-même ne teste JAMAIS son appelant (§9 bis de REPRISE.md, défaut
  // n° 10). `..._returns_the_source_not_the_grid` et
  // `..._survives_a_resize` prouvent que la correspondance EXISTE et
  // qu'elle survit à un redimensionnement -- ils ne prouvent pas que
  // quelqu'un s'en sert, et rien dans ce jalon ne le prouvera. C'est
  // assumé, et c'est précisément pourquoi l'exception est déclarée ici,
  // sur place, plutôt que laissée à la lecture d'un tableau de plan. CE
  // PARAGRAPHE DOIT ÊTRE RETIRÉ le jour où la sélection les appelle.
  [[nodiscard]] virtual std::string text_in_range(SourcePos a, SourcePos b) const = 0;

  // La position source de la cellule (x, y) de la fenêtre peinte, ou nullopt.
  //
  // ORPHELINE DÉCLARÉE, ET DÉLIBÉRÉE (tâche 7) : même raison que
  // text_in_range() ci-dessus, même retrait attendu au même moment -- la
  // sélection appelle les deux ensemble (ancre et point courant).
  //
  // ⚠️ MÊME `uint32_t scroll` QUE paint(), ET POUR LA MÊME RAISON : cette
  // signature portait le même rétrécissement silencieux, et c'est la
  // SÉLECTION du jalon 4 qui en aurait hérité -- elle aurait désigné un
  // offset source situé 65 536 rangées trop haut, le pire mode d'échec
  // possible pour une copie de texte.
  [[nodiscard]] virtual std::optional<SourcePos> source_at(uint16_t x, uint16_t y,
                                                            uint32_t scroll) const = 0;

  // L'URL DU LIEN SOUS CETTE CELLULE, DÉJÀ RÉSOLUE contre la base du
  // document, ou nullopt. PlainTextPage rend toujours nullopt.
  //
  // ⚠️ RÉSOLUE ICI, ET PAS CHEZ L'APPELANT : la base est
  // Document::base_url(), et RendererCore ne voit pas le DOM -- il ne
  // tient que TabState::current_url, qui est l'URL DEMANDÉE. Les deux sont
  // égales au J2 (aucune redirection) et DIVERGENT au J5a, où la base doit
  // être l'URL FINALE. Résoudre chez l'appelant marcherait aujourd'hui et
  // obligerait à corriger CHAQUE site de résolution le jour où les
  // redirections arrivent.
  //
  // ⚠️ MÊME `uint32_t scroll` QUE paint() ET source_at(), ET POUR LA MÊME
  // RAISON : un uint16_t y aurait reproduit le rebouclage silencieux
  // au-delà de la rangée 65 535 corrigé à la revue finale du J1.
  //
  // APPELANT DE PRODUCTION (tâche 11) : la branche `Press` de `MouseIn`
  // dans `RendererCore::run()`.
  // ⚠️ DEUX ISSUES, ET LES DISTINGUER **EST** LE CORRECTIF. `link_at()` rendait
  // `std::optional<Url>` : l'échec d'ANALYSE d'un `href` devenait le même
  // `nullopt` que « pas de lien ici », et l'appelant ne pouvait plus les
  // séparer. Un clic sur `<a href="http://[casse">` ne peignait donc RIEN --
  // silencieux, sur un jalon « souris d'abord » -- alors que le §13 de la spec
  // du jalon 2 distingue explicitement les deux lignes et exige, pour un
  // `href` non analysable contre la base, une page « URL invalide : … »,
  // exactement comme la branche `Navigate` du J1. L'incohérence était interne
  // à la même fonction : `activate_link()` peint bien « URL invalide : lien
  // trop long » pour l'AUTRE motif de refus.
  struct LinkHit {
    bool has_href = false;    // un ancêtre porte un href, analysable ou non
    std::string href;         // le href BRUT, pour le nommer à l'utilisateur
    std::optional<Url> url;   // vide ssi has_href && href inanalysable
  };
  [[nodiscard]] virtual LinkHit link_at(uint16_t x, uint16_t y,
                                        uint32_t scroll) const = 0;

  // LA RANGÉE OÙ COMMENCE L'ÉLÉMENT D'IDENTIFIANT `id`, ou nullopt.
  // PlainTextPage rend toujours nullopt.
  //
  // ⚠️ VIRTUELLE, ET C'EST LA RÈGLE DE COUCHES QUI LE DÉCIDE : la chaîne
  // element_by_id() -> span() -> première rangée de la liste traverse le
  // DOM, que RendererCore ne voit pas. La faire chez l'appelant exigerait
  // un dynamic_cast<HtmlPage*> en production -- une seconde porte.
  //
  // ⚠️ N'A DE SENS QU'APRÈS layout() : la correspondance décalage ->
  // rangée n'existe pas tant que la liste d'affichage n'est pas bâtie.
  // C'est pourquoi l'appelant l'invoque APRÈS la passe de mise en page, et
  // seulement sur Halt::Done.
  //
  // APPELANT DE PRODUCTION (tâche 11) : `apply_fragment()`, dans
  // web/renderer/renderer.cpp.
  [[nodiscard]] virtual std::optional<uint32_t> row_of_fragment(std::string_view id) const = 0;

  // LE TITRE DU DOCUMENT, ou une vue VIDE. PlainTextPage rend toujours
  // vide -- un fichier texte n'a pas de titre, et en inventer un depuis le
  // nom de fichier serait une devinette affichée comme un fait.
  //
  // ⚠️ LA VUE EST VALIDE JUSQU'À LA PROCHAINE MUTATION DU DOCUMENT.
  // L'appelant (renderer.cpp) en fait une std::string immédiatement, parce
  // qu'il la borne et la range dans Status.
  //
  // APPELANT DE PRODUCTION (tâche 11) : la construction de `Status` dans
  // `RendererCore::run()`, à la place de la constante `"Navigateur"`.
  [[nodiscard]] virtual std::string_view title() const = 0;
};

// Un document texte brut : replié mot par mot à la largeur du viewport,
// jamais relayouté par un défilement. Le futur document HTML (J2) partagera
// l'interface Page mais pas cette classe.
class PlainTextPage : public Page {
 public:
  explicit PlainTextPage(std::string source);

  [[nodiscard]] Halt layout(uint16_t cols, Interrupt& in) override;
  void paint(Grid& out, uint32_t scroll, uint16_t rows) const override;
  [[nodiscard]] uint32_t height() const override;
  [[nodiscard]] std::string text_in_range(SourcePos a, SourcePos b) const override;
  [[nodiscard]] std::optional<SourcePos> source_at(uint16_t x, uint16_t y,
                                                    uint32_t scroll) const override;
  [[nodiscard]] LinkHit link_at(uint16_t x, uint16_t y, uint32_t scroll) const override;
  [[nodiscard]] std::optional<uint32_t> row_of_fragment(std::string_view id) const override;
  [[nodiscard]] std::string_view title() const override;

  // COMPTE LES layout() RÉELS, PAS LES paint(). C'est le compteur qui rend
  // observable la propriété qui décide de tout ce fichier : un défilement
  // (paint() seul, à scroll variable) ne doit JAMAIS le faire bouger.
  uint32_t layout_count_for_tests() const { return layout_count_; }

 private:
  // Une rangée déjà repliée, prête à peindre.
  struct Row {
    // UTF-8 assaini : aucun octet de contrôle ne le traverse (§ ci-dessous).
    std::string text;

    // colonne -> offset SOURCE. INVARIANT, et il est vrai PAR CONSTRUCTION :
    // `col_offset.size() <= cols_`, et c'est EXACTEMENT l'ensemble des
    // colonnes que paint() remplira avec le contenu de cette rangée -- ni
    // plus (une cellule qu'on pourrait sélectionner sans la voir), ni moins.
    // Un glyphe n'y inscrit ses colonnes que s'il tient entièrement dans la
    // rangée, la même condition que paint() applique : c'est ce qui fait de
    // source_at() l'exacte réciproque de paint().
    std::vector<size_t> col_offset;
  };

  // Réplie UNE ligne logique (déjà coupée sur \n / \r\n par layout()) en
  // une ou plusieurs Row, ajoutées à `out`. `line_offset` est l'offset
  // SOURCE du premier octet de `line`.
  void wrap_line(std::string_view line, size_t line_offset, uint16_t cols,
                 std::vector<Row>& out, Interrupt& in) const;

  std::string source_;
  uint16_t cols_ = 0;
  std::vector<Row> rows_;
  uint32_t layout_count_ = 0;
};

}  // namespace sshos::web
