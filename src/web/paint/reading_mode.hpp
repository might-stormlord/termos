#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "render/cell.hpp"
#include "web/dom/document.hpp"
#include "web/dom/node.hpp"
#include "web/engine/halt.hpp"
#include "web/engine/interrupt.hpp"
#include "web/paint/display_list.hpp"

namespace sshos::web::paint {

// LE CONTEXTE HÉRITÉ D'UN BLOC -- §10.3. Recalculé À CHAQUE TENTATIVE (jamais
// stocké entre deux reprises) : il ne dépend que de (doc, owner, premier), et
// aucun des trois ne peut changer entre un Halt::Stopped et la reprise
// suivante -- une mutation aurait déjà rendu le bloc périmé plus haut dans
// rebuild(), et un redimensionnement n'affecte que le repli, pas ce
// contexte. Le recalculer est donc TOUJOURS sûr, et bien meilleur marché
// qu'un second état à invalider.
struct BlockContext {
  uint16_t indent = 0;        // colonnes de retrait
  std::string prefix;         // « │ » par blockquote englobant, UTF-8
  std::string marker;         // « • » ou « N. » -- seulement sur un <li>
  bool pre = false;
  bool leading_blank = false; // la règle de l'interligne, quatre clauses
  uint16_t attrs = 0;         // Bold pour h1..h6
  bool rule_under = false;    // h1 et h2 seulement
  bool fill_rule = false;     // <hr> : la rangée EST le filet
  bool is_list_container = false;  // <ul>/<ol> eux-mêmes
  // ⚠️ TOUR DE CORRECTION 1. Un <ul>/<ol> SANS AUCUN <li> ne doit PAS
  // réclamer la quatrième clause de l'interligne : sans ce champ, une liste
  // vide ouvre sa propre rangée vide (clause 4, "propriétaire <ul>/<ol>")
  // PUIS le bloc suivant, la croyant être du contenu réel, ouvre LA SIENNE
  // -- deux rangées vides au lieu d'une, en milieu de document comme en fin.
  bool list_has_items = false;
};

class ReadingModeBuilder {
 public:
  // DOM + LARGEUR -> LISTE D'AFFICHAGE.
  //
  // ⚠️ PAS DE out.clear() -- §10.2, tâche 7. Un bloc de la liste est PÉRIMÉ
  // ssi son propriétaire a changé, ssi `doc.subtree_modified(owner) >
  // built_at_revision`, ssi `built_at_cols != cols`, ou ssi sa position de
  // tête a changé (`built_at_first`). Cas :
  // web_paint_reading_mode_a_width_change_rebuilds_every_block,
  // web_paint_reading_mode_a_second_pass_rebuilds_nothing,
  // web_paint_scrolling_an_html_page_rebuilds_nothing.
  //
  // GRAIN DE L'INTERRUPTION : le GLYPHE au rassemblement, la RANGÉE au
  // repli -- exactement les deux grains de wrap_line() (page.cpp).
  // ⚠️ SUR in.stopped() ON REND Halt::Stopped EN GARDANT CE QUI EST BÂTI, ET
  // LA REPRISE EST INCRÉMENTALE À DEUX GRAINS -- PAR BLOC *ET*, À L'INTÉRIEUR
  // D'UN MÊME BLOC (`en_cours_` ci-dessous). Hérité de la tâche 7 (tour de
  // correction 1) et ÉTENDU ici : le mode lecture complet ajoute des PHASES
  // (rassemblement stylé, repli pre/prose/liste/citation) mais ne retire RIEN
  // à la reprise -- une phase non reprenable rouvrirait le Critical que la
  // tâche 7 a fermé. Cas :
  // web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped,
  // web_paint_reading_mode_a_continuous_burst_of_stop_still_converges,
  // web_paint_reading_mode_an_ordinary_paragraph_survives_a_continuous_burst.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR. Sans lui, le
  // cache de `rang_du_li()` n'a AUCUNE propriété observable et son cas ne
  // pourrait asserter qu'un DÉLAI -- c'est-à-dire une horloge, sur un chemin
  // où la marge sous ASan ne l'autorise pas. Il compte les pas de parcours de
  // fratrie payés pour numéroter les `<li>`.
  [[nodiscard]] size_t rank_steps_for_tests() const { return rang_pas_; }

 private:
  // UN GLYPHE DÉCODÉ, ÉTENDU (tâche 8) au style hérité, au nœud d'origine et
  // au SAUT DE RANGÉE FORCÉ (`<br>`, ou `\n` d'un `<pre>`). Un glyphe
  // `hard_break` ne se peint jamais : c'est un marqueur pour le repli, pas
  // du contenu -- `ch`/`width`/`offset` n'y sont pas significatifs.
  struct Glyph {
    char32_t ch = 0;
    int width = 0;
    size_t offset = 0;          // décalage OCTET dans le flux décodé
    sshos::Style style;
    dom::NodeId node;
    bool hard_break = false;
  };

  // L'ÉTAT DE REPRISE DU BLOC PÉRIMÉ EN COURS -- vide entre deux blocs.
  // Hérité de la tâche 7, ÉTENDU pour porter le style hérité le long de la
  // pile explicite (`PileItem`) et l'état propre au mode `<pre>` (`col_pre`,
  // la colonne courante pour la tabulation, remise à zéro à chaque saut).
  struct Reprise {
    dom::NodeId owner;

    // PHASE 1, RASSEMBLEMENT : pile explicite (jamais la pile d'appel,
    // §C2 tâche 2) portant, PAR ENTRÉE, le style hérité de la descente --
    // c'est ce qu'un appel récursif ferait porter par la pile d'appel
    // elle-même ; ici il doit vivre dans la donnée, pour survivre à une
    // interruption.
    struct PileItem {
      dom::NodeId id;
      sshos::Style style;
    };
    std::vector<PileItem> pile;
    bool amorce = false;        // la pile a-t-elle déjà été semée ?
    dom::NodeId noeud_texte;
    sshos::Style style_texte;
    size_t position = 0;
    bool espace_en_attente = false;
    size_t col_pre = 0;         // colonne courante en <pre>, pour la tabulation
    std::vector<Glyph> glyphes;
    bool rassemblement_fini = false;

    // PHASE 2, REPLI.
    uint16_t cols = 0;
    size_t position_repli = 0;
  };
  std::optional<Reprise> en_cours_;

  // LES DEUX TABLES DE COÛT, RECALCULÉES À CHAQUE rebuild() -- jamais un état
  // à invalider : `rebuild()` est le seul point d'entrée public, et le
  // document ne change pas pendant qu'il tourne.
  std::vector<uint8_t> contient_bloc_;              // indexé par NodeId::index
  dom::NodeId rang_ol_;                             // le <ol> que `rangs_` décrit
  std::unordered_map<uint32_t, uint32_t> rangs_;    // index de <li> -> rang
  size_t rang_pas_ = 0;                             // voir rank_steps_for_tests()

  [[nodiscard]] std::vector<dom::NodeId> block_owners(const dom::Document& doc);
  [[nodiscard]] BlockContext context_of(const dom::Document& doc, dom::NodeId owner,
                                        bool premier);

  // VRAI ssi `n` porte SOUS LUI un élément de bloc atteignable sans traverser
  // un autre bloc. C'est ce qui distingue un conteneur MIXTE (du texte nu ou
  // de l'inline à côté d'un bloc, `<body>hello<p>world</p>bye</body>`) d'un
  // conteneur PUR (`<p>texte</p>`). Un conteneur mixte se scinde en COURSES
  // (block_owners()) et ne rassemble RIEN lui-même (build_block()).
  //
  // ⚠️ « SOUS LUI », PAS « ENFANT DIRECT » : voir reading_mode.cpp pour le
  // Critical que la version « enfant direct » laissait ouvert (texte peint
  // deux fois, dans le mauvais ordre, dès qu'un élément EN LIGNE contenait un
  // bloc). Répondu par une table calculée UNE FOIS par rebuild().
  [[nodiscard]] bool contient_un_bloc(dom::NodeId n) const;
  void calculer_contient_bloc(const dom::Document& doc);

  // LA CONTRIBUTION PROPRE D'UN NŒUD À SON CONTEXTE. Membre (et non fonction
  // libre) depuis que le rang d'un `<li>` sous `<ol>` passe par un cache.
  void appliquer_self(const dom::Document& doc, dom::NodeId n, BlockContext& ctx);

  // LE RANG D'UN `<li>` PARMI LES `<li>` DE SON `<ol>`, MÉMOÏSÉ PAR LISTE.
  // ⚠️ IL L'ÉTAIT RECALCULÉ EN PARCOURANT TOUS LES FRÈRES PRÉCÉDENTS, UNE FOIS
  // PAR `<li>` ET À CHAQUE RECONSTRUCTION : O(n²) sur le nombre d'éléments.
  // Mesuré par la revue finale, reconstruction seule (largeur changée, sans
  // réanalyse), `<ul>` en témoin -- même arbre, seule la ligne du rang diffère :
  //     n=1 000 : <ul> 3,6 ms / <ol> 80,1 ms
  //     n=2 000 : <ul> 7,0 ms / <ol> 239,1 ms
  //     n=4 000 : <ul> 14,2 ms / <ol> 700,7 ms
  //     n=8 000 : <ul> 46,7 ms / <ol> 2 744,7 ms
  // `<ul>` double, `<ol>` quadruple -- et CHAQUE redimensionnement d'une
  // fenêtre affichant un index numéroté repayait les 2,7 s.
  // Cas : web_paint_reading_mode_a_long_ordered_list_is_not_quadratic.
  [[nodiscard]] uint32_t rang_du_li(const dom::Document& doc, dom::NodeId li, dom::NodeId ol);

  // `dernier` et `contenu_avant` portent la rangée de FIN de document
  // (justifiée empiriquement, voir Block::built_at_last) : le dernier
  // propriétaire de la liste, s'il a lui-même du contenu ou si un bloc
  // antérieur en a déjà produit, gagne une rangée vide de queue.
  [[nodiscard]] Halt build_block(const dom::Document& doc, uint16_t cols, bool premier,
                                 bool dernier, bool contenu_avant, Interrupt& in, Block& out);

  // Rendent FAUX ssi interrompu (auquel cas `r` porte l'état exact de reprise).
  [[nodiscard]] bool continuer_rassemblement(const dom::Document& doc, const BlockContext& ctx,
                                             Interrupt& in, Reprise& r) const;
  [[nodiscard]] bool continuer_noeud_texte(const dom::Document& doc, const BlockContext& ctx,
                                           Interrupt& in, Reprise& r) const;
  // Rend FAUX ssi interrompu. `pre` distingue le repli BRUTAL, verbatim, sans
  // absorption d'espace (<pre>) du repli GREEDY sur frontière de mots avec
  // espaces réduits (tout le reste).
  [[nodiscard]] static bool continuer_repli(const BlockContext& ctx, uint16_t cols, bool pre,
                                            Interrupt& in, Reprise& r, Block& out);

  // COMPOSENT UNE RANGÉE : indentation, préfixe, marqueur (première rangée
  // seulement, en creux ailleurs -- le retrait suspendu), puis le contenu
  // [debut, fin) de `glyphes`. Statiques : ils ne lisent que leurs arguments.
  // ⚠️ `cols` A ÉTÉ AJOUTÉ PAR LA VAGUE DE CORRECTION FINALE, ET IL FERME UNE
  // PERTE DE CONTENU. La décoration (retrait, préfixe de citation, marqueur)
  // était posée sans plafond ; `HtmlPage::paint()`, lui, s'arrête à `cols`.
  // Sous 5 colonnes, la gouttière `  │ ` d'un `<blockquote>` occupait TOUTE la
  // rangée et le contenu, placé après elle, n'était JAMAIS peint -- mesuré :
  // `<blockquote>abc def</blockquote>` à 3 et à 4 colonnes rendait six rangées
  // `  │` et ZÉRO caractère de contenu, pendant que le commentaire de
  // `continuer_repli()` affirmait que « le CONTENU garde toujours au moins une
  // colonne pour progresser (rien ne se perd) ». La décoration est désormais
  // tronquée à `cols - 1` : c'est le contenu qui garde la dernière colonne,
  // et l'invariant que la prose annonçait devient vrai.
  [[nodiscard]] static RowLine make_row(const BlockContext& ctx, bool premiere, uint16_t cols,
                                        const std::vector<Glyph>& glyphes, size_t debut,
                                        size_t fin);
  // UNE RANGÉE DE FILET PLEINE LARGEUR (<hr>, et le filet sous h1/h2), POSÉE
  // DERRIÈRE LES DÉCORATIONS DU BLOC.
  // ⚠️ ELLE LES IGNORAIT : les deux filets s'écrivaient `for (x = 0; x < cols;
  // ++x)`, sans `ctx.indent` ni `ctx.prefix`. Dans un `<blockquote>`, la
  // gouttière `│` s'interrompait et le filet SORTAIT de la citation.
  [[nodiscard]] static RowLine make_rule_row(const BlockContext& ctx, bool premiere,
                                             uint16_t cols);
  static void push_deco(RowLine& row, char32_t cp);
  static void push_deco_str(RowLine& row, const std::string& s);
  static void push_glyph(RowLine& row, const Glyph& g);
};

}  // namespace sshos::web::paint
