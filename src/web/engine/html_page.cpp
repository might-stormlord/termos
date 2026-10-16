#include "web/engine/html_page.hpp"

#include <algorithm>
#include <utility>

#include "common/utf8.hpp"
#include "render/width.hpp"
#include "web/text/sniff.hpp"

namespace sshos::web {
namespace {

// TROISIÈME COPIE DE push_cell DANS CE DÉPÔT, ET ELLE EST DÉCLARÉE COMME
// TELLE : les deux autres vivent anonymes dans web/renderer/renderer.cpp
// (RowBuilder) et web/engine/page.cpp. Les partager exigerait un en-tête neuf
// sous render/ pour trois lignes, et la fusion de plages porte déjà DEUX
// équivalences de mutation déclarées, au même argument (le nombre de plages
// est borné par `cols`, la largeur et le texte sont identiques fusionnés ou
// non). Cette duplication est un CHOIX, pas un oubli ; le jour où une
// quatrième apparaît, c'est l'extraction qu'il faut faire.
void push_cell(WireRow& row, char32_t ch, Color fg, Color bg, uint16_t attrs) {
  if (!row.runs.empty()) {
    WireRun& last = row.runs.back();
    if (last.ch == ch && last.fg == fg && last.bg == bg && last.attrs == attrs &&
        last.count < 0xFFFF) {
      ++last.count;
      return;
    }
  }
  row.runs.push_back(WireRun{ch, fg, bg, attrs, 1});
}

}  // namespace

HtmlPage::HtmlPage(std::string source, std::string_view charset_label, Url base)
    : src_(std::move(source)),
      doc_(std::move(base)),
      mut_(doc_),
      parser_(std::in_place, mut_, doc_.root()),
      // ⚠️ LE POINT OÙ decide() ENTRE EN PRODUCTION (§6). `head` est BORNÉ à
      // kSniffBytes -- au-delà, c'est le <meta> tardif et le redémarrage
      // (maybe_restart_encoding()) qui prennent le relais, jamais ce
      // constructeur.
      dec_(text::decide(
          std::string_view(src_).substr(0, std::min(src_.size(), text::kSniffBytes)),
          charset_label)) {}

std::string_view HtmlPage::next_slice() {
  const size_t n = std::min(kFeedSlice, src_.size() - fed_);
  const std::string_view s(src_.data() + fed_, n);
  fed_ += n;
  return s;
}

Halt HtmlPage::layout(uint16_t cols, Interrupt& in) {
  cols_ = cols;
  while (!parse_done_) {
    switch (parser_->pump(in)) {
      case html::ParseStatus::Done:
        parse_done_ = true;
        break;
      case html::ParseStatus::Interrupted:
        // LE DOCUMENT RESTE À MI-CHEMIN, ET C'EST REPRENABLE : rien n'est
        // jeté, la prochaine passe reprend au même octet.
        return Halt::Stopped;
      case html::ParseStatus::NeedInput:
        // LA TRANCHE SUIVANTE. C'est ce bloc qui rend la reprise au milieu
        // d'un jeton exercée en PRODUCTION, sur chaque page. Au J5a les
        // tranches viennent de la socket : ce bloc ne change pas.
        if (fed_ >= src_.size()) {
          if (!closed_) {
            parser_->append(dec_.finish());
            parser_->close();
            closed_ = true;
          }
          break;
        }
        parser_->append(dec_.decode(next_slice()));
        break;
      case html::ParseStatus::AwaitingScript:
        // LA SPÉCIFICATION OBSERVABLE DU J2, ET CE N'EST PAS UN BOUCHON :
        // « les scripts ne font rien ». Le chemin est traversé POUR DE
        // VRAI dès qu'une page contient un <script> ; seul le CORPS attend
        // le J3, où ce bloc devient bind::run_script(host_,
        // parser_->pending_script()).
        //
        // ⚠️ AUCUN JOURNAL ICI, ET AUCUN COMPTEUR NON PLUS. web/engine
        // gagnerait une arête vers daemon/ que couches.py n'exempte que
        // pour web/renderer, et un `scripts_ignored_` serait un champ SANS
        // LECTEUR dans le fichier même qui existe pour fermer ce défaut.
        // La déclaration à l'utilisateur passera par la PAGE : la rangée
        // de diagnostic que la tâche 22 du J3 branche dans
        // web/paint/reading_mode.cpp. La rangée « ⟨script ignoré⟩ » du J2
        // n'existe plus (retirée à la tâche 0 du J3 : fausse dès qu'un
        // moteur existe) -- d'ici là, un <script> ne laisse aucune trace.
        //
        // ⚠️ ET CET APPEL EST SUR LE CHEMIN DE SORTIE UNIQUE DU SCRIPT AU
        // J2. Le retirer ne casse aucune assertion : il fait tourner cette
        // boucle POUR TOUJOURS (pump() rend AwaitingScript sans consommer).
        // Cas : web_page_html_a_page_with_two_scripts_finishes_its_layout,
        // qui discrimine par dépassement de délai.
        parser_->resume_after_script();
        break;
    }
    // §6, EN FIN DE CORPS DE BOUCLE : c'est ce qui permet à un <meta charset>
    // découvert AVANT même la fin du document de déclencher le redémarrage
    // tout de suite, sans attendre `Done` -- et, si `parse_done_` vient
    // d'être posé par le `case Done` ci-dessus, c'est aussi ce qui permet à
    // restart_with() de le REMETTRE à faux et de faire continuer la boucle
    // avec le parseur neuf.
    maybe_restart_encoding();
  }
  return builder_.rebuild(doc_, cols, in, list_);
}

void HtmlPage::maybe_restart_encoding() {
  // ⚠️ `restarted_` N'EST PAS DE LA PRUDENCE, C'EST UNE BORNE DE TERMINAISON --
  // ET LE CAS QUI ÉTAIT NOMMÉ ICI NE LA DISCRIMINAIT PAS.
  //
  // Le cas cité était `..._a_second_contradictory_meta_charset_is_ignored`, et
  // retirer ce `return` le laissait VERT : après `restart_with()`, le
  // TreeBuilder est NEUF, son verrou « LE PREMIER GAGNE » retrouve LE MÊME
  // premier <meta>, égal cette fois au décodeur -- la boucle converge par
  // POINT FIXE, sans ce garde. Une déclaration de non-couverture avait été
  // retirée du code au profit d'un « Cas : … » qui n'avait pas été gagné.
  //
  // LE POINT FIXE SE CASSE, ET VOICI COMMENT. `TreeBuilder::note_encoding()`
  // ignore un <meta> dont le décalage est sous `kSniffBytes` -- décalage du
  // FLUX DÉCODÉ, pas des octets bruts. Or windows-1252 rend DEUX octets UTF-8
  // par octet haut là où l'UTF-8 valide passe à l'identique : un même <meta>
  // peut donc être AU-DELÀ du pré-balayage dans une passe et EN DEÇÀ dans
  // l'autre, et la seconde passe verrouille sur un <meta> DIFFÉRENT. MESURÉ,
  // ce garde retiré : la mise en page ne rend JAMAIS la main (timeout 10 s ->
  // rc=124), et sous Interrupt armée elle compte 1 347 redémarrages.
  // Cas : web_page_html_two_metas_that_swap_places_between_passes_still_terminate
  if (restarted_) return;
  const std::optional<text::Encoding> e = parser_->tree_builder().discovered_encoding();
  if (!e || *e == dec_.encoding()) return;
  restarted_ = true;
  ++encoding_restarts_;
  mut_.clear_children(doc_.root());  // -> Mutation::remove(), en boucle
  restart_with(*e);
}

void HtmlPage::restart_with(text::Encoding e) {
  dec_ = text::Decoder(e);
  fed_ = 0;   // les octets BRUTS de src_ sont redécodés depuis le début
  parse_done_ = false;
  closed_ = false;                      // dec_.finish()/parser_->close() n'ont pas eu lieu
  parser_.emplace(mut_, doc_.root());   // analyseur NEUF : voir l'en-tête
  list_ = paint::DisplayList{};         // aucun bloc ne survit à un arbre vidé
  // ⚠️ ET LE BÂTISSEUR AVEC EUX. Il ne l'était pas : `list_` repartait à neuf
  // mais `builder_` gardait son `en_cours_` -- l'état de reprise d'un bloc
  // interrompu, qui désigne un PROPRIÉTAIRE de l'arbre qu'on vient de vider.
  // Inatteignable au J2 (`rebuild()` ne tourne qu'après `parse_done_`, et la
  // boucle d'analyse ne repasse jamais ensuite, donc `en_cours_` est toujours
  // vide quand un redémarrage d'encodage a lieu) ; vivant au J3, où
  // `document.write` fera repasser l'analyse après une mise en page. Un état
  // de reprise qui survit à la disparition de son sujet est le motif exact
  // que `NodeId::gen` existe pour rendre visible -- ici il suffisait de ne
  // pas le garder.
  builder_ = paint::ReadingModeBuilder{};
}

void HtmlPage::paint(Grid& out, uint32_t scroll, uint16_t rows) const {
  out.cols = cols_;
  out.rows = rows;
  out.rows_data.clear();

  for (uint16_t y = 0; y < rows; ++y) {
    WireRow wr;
    wr.y = y;
    uint16_t x = 0;
    const uint32_t abs_row = scroll + y;
    // ⚠️ `scroll` EST UN uint32_t, COMME height() ET COMME TabState::scroll :
    // un uint16_t reproduirait le rebouclage silencieux au-delà de la rangée
    // 65 535 que la revue finale du J1 a corrigé (page.hpp:54-62).
    if (abs_row < height()) {
      for (const paint::Segment& s : list_.row(abs_row).segments) {
        size_t p = 0;
        while (p < s.text.size() && x < cols_) {
          char32_t cp = 0;
          const size_t used = utf8_decode(s.text, p, cp);
          p += used;
          const int w = char_width(cp);
          // Largeur 0 (marque combinante) : sautée, EXACTEMENT comme à la
          // construction de la rangée -- render/cell.hpp ne représente pas
          // les graphèmes composés d'un point de code combinant.
          if (w == 0) continue;
          if (x + w > cols_) break;
          push_cell(wr, cp, s.style.fg, s.style.bg, s.style.attrs);
          x = static_cast<uint16_t>(x + w);
        }
      }
    }
    for (; x < cols_; ++x) push_cell(wr, U' ', Color::def(), Color::def(), 0);
    out.rows_data.push_back(std::move(wr));
  }
}

uint32_t HtmlPage::height() const { return list_.height(); }

// LES DEUX CONVERSIONS SourcePos <-> size_t DU MOTEUR, ET ELLES SONT ICI, EN
// UN SEUL ENDROIT (règle R-C2). web/paint ne connaît que des size_t nus.
std::string HtmlPage::text_in_range(SourcePos a, SourcePos b) const {
  return list_.text_in_range(a.offset, b.offset);
}

std::optional<SourcePos> HtmlPage::source_at(uint16_t x, uint16_t y, uint32_t scroll) const {
  const std::optional<size_t> off = list_.source_at(x, scroll + y);
  if (!off) return std::nullopt;
  return SourcePos{*off};
}

Page::LinkHit HtmlPage::link_at(uint16_t x, uint16_t y, uint32_t scroll) const {
  const dom::NodeId touche = list_.node_at(x, scroll + static_cast<uint32_t>(y));
  // ⚠️ ON REMONTE PAR Document::parent() JUSQU'AU PREMIER ANCÊTRE PORTANT
  // UN href : c'est ce qui rend cliquable le <strong> à l'intérieur d'un
  // <a>. Sans la remontée, la moitié des liens réels seraient morts sur
  // leur partie en gras.
  //
  // ⚠️ ET C'EST doc_.attr() DIRECTEMENT, JAMAIS DomHost::get_property() :
  // ce gestionnaire est du C++, passer par le pont serait de la
  // CÉRÉMONIE, et un appelant de cérémonie ne prouve rien (§9 bis de
  // REPRISE.md, défaut n° 10).
  for (dom::NodeId n = touche; n.valid();) {
    if (const std::optional<std::string_view> href = doc_.attr(n, "href")) {
      // ⚠️ ON REND `has_href` MÊME QUAND L'ANALYSE ÉCHOUE : c'est ce qui
      // permet à l'appelant de dire « URL invalide : … » (§13) au lieu de ne
      // rien faire du tout. Voir Page::LinkHit (page.hpp).
      LinkHit hit;
      hit.has_href = true;
      hit.href.assign(*href);
      hit.url = parse_url(*href, &doc_.base_url());
      return hit;
    }
    const std::optional<dom::NodeId> p = doc_.parent(n);
    if (!p) break;
    n = *p;
  }
  return LinkHit{};
}

std::optional<uint32_t> HtmlPage::row_of_fragment(std::string_view id) const {
  const dom::NodeId cible = doc_.element_by_id(id);
  if (!cible.valid()) return std::nullopt;
  const std::optional<dom::SourceSpan> sp = doc_.span(cible);
  if (!sp) return std::nullopt;
  // UNE PASSE SUR LA LISTE, DANS L'ORDRE DU DOCUMENT : la première rangée
  // dont un décalage source atteint celui de l'élément.
  //
  // ⚠️ DIVERGENCE DÉCLARÉE PAR RAPPORT AU PSEUDOCODE DU BRIEF (rapport de
  // tâche) : `off != paint::kNoSource` GARDE LA COMPARAISON. Sans elle,
  // une colonne de DÉCORATION (puce de <li>, préfixe de <blockquote>,
  // filet de <hr>, indentation) porte `kNoSource ==
  // static_cast<size_t>(-1)`, la plus grande valeur qu'un size_t puisse
  // prendre -- `off >= sp->begin` y est alors TOUJOURS vrai, quel que soit
  // `sp->begin`. Sur une page qui commence par une liste (exactement
  // l'exemple de table des matières du §12.2 de la spec), row_of_fragment()
  // rendrait la rangée du PREMIER <li> décoré rencontré, jamais celle de
  // l'ancre visée. Cas : web_page_html_row_of_fragment_skips_decoration_
  // columns_to_find_the_right_row.
  for (uint32_t y = 0; y < list_.height(); ++y) {
    for (const paint::Segment& s : list_.row(y).segments) {
      for (const size_t off : s.col_source) {
        if (off != paint::kNoSource && off >= sp->begin) return y;
      }
    }
  }
  return std::nullopt;
}

std::string_view HtmlPage::title() const { return doc_.title(); }

}  // namespace sshos::web
