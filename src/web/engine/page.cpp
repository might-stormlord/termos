#include "web/engine/page.hpp"

#include <algorithm>
#include <utility>

#include "common/utf8.hpp"
#include "render/width.hpp"

namespace sshos::web {
namespace {

// Caractère de remplacement, MÊME CONVENTION que common/utf8.hpp (décodage
// et encodage UTF-8 invalides). Réutiliser 0xFFFD plutôt qu'inventer un
// second symbole d'« illisible » : le projet n'en a besoin que d'un seul.
constexpr char32_t kReplacement = 0xFFFD;

// MÊME FRONTIÈRE que le premier embranchement de char_width()
// (render/width.hpp) : C0 (< 0x20), DEL et C1 (0x7F..0x9F). Ne PAS élargir
// aux marques combinantes -- elles aussi de largeur 0 dans char_width(),
// mais légitimes : composer avec le caractère qui précède, précisément ce
// qu'un octet de contrôle ne fait jamais.
bool is_control(char32_t cp) { return cp < 0x20 || (cp >= 0x7F && cp < 0xA0); }

// Assemble une rangée en FUSIONNANT les plages identiques -- même discipline
// que RowBuilder dans web/renderer/renderer.cpp (non partagée : elle vit
// anonyme dans ce .cpp-là), pour la même raison : une plage par cellule
// coûterait 18 octets par colonne sur le fil.
//
// ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI (campagne de la tâche 7,
// M4_row_builder_never_merges_runs). C'est LE MÊME ARGUMENT que celui déjà
// déclaré pour RowBuilder dans web/renderer/renderer.cpp (campagne de la
// tâche 3, M16_row_builder_never_merges_runs), et il est repris ici parce
// que c'est la même discipline sur la même structure -- pas parce qu'on
// n'a pas cherché de cas.
//
// AUCUNE ENTRÉE ATTEIGNABLE NE DISTINGUE LES DEUX, et voici les trois
// canaux par lesquels elle pourrait, chacun fermé :
//   1. LE TEXTE. row_text() et row_codepoints(), dans les tests,
//      développent `run.count` plage par plage : « aaa » en une plage de 3
//      et en trois plages de 1 rendent la même chaîne, caractère pour
//      caractère.
//   2. LA LARGEUR. Tout ce qui borne une rangée somme `char_width(ch) *
//      run.count` (web/wire/wire.cpp), jamais le nombre de plages : la
//      somme est identique, fusionnée ou non.
//   3. LE NOMBRE DE PLAGES. C'est le seul canal réellement sensible à la
//      fusion, et le décodeur du fil le borne (`nruns > g.cols` -> trame
//      refusée). Il reste INATTEIGNABLE : paint() n'appelle push_cell()
//      qu'après avoir vérifié qu'une colonne au moins reste libre, et
//      saute les glyphes de largeur 0 -- donc le nombre d'appels, et donc
//      le nombre de plages NON fusionnées, est majoré par `cols_`
//      lui-même. Ne pas fusionner produit au pire `cols_` plages pour
//      `cols_` colonnes, jamais davantage : la borne ne peut pas être
//      franchie par ce chemin. La fusion ne fait que la desserrer.
// Reste la taille sur le fil, que rien de ce jalon ne mesure -- et que
// rien ne peut mesurer aujourd'hui, puisque aucun appelant de production
// ne relie encore Page::paint() à l'encodeur (tâche 9 bis). C'est une
// optimisation d'encodage, pas un comportement observable. Laissée
// survivante plutôt que couverte par un cas qui ne prouverait rien.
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

// LA TAILLE D'UN BLOC DE BALAYAGE. Les deux traversées qui n'ont rien à
// décoder -- la recherche du prochain `\n` et le calcul d'étendue d'un mot
// -- cèdent la main tous les kScanChunk éléments plutôt qu'à chaque
// élément : elles ne font qu'avancer un indice, et une consultation par
// octet coûterait plus que le balayage lui-même. 4096 borne leur pire
// intervalle à une fraction de milliseconde tout en laissant intacte la
// cadence des boucles voisines (Interrupt ne consulte sa source qu'un
// passage sur kPollInterval).
constexpr size_t kScanChunk = 4096;

}  // namespace

PlainTextPage::PlainTextPage(std::string source) : source_(std::move(source)) {}

void PlainTextPage::wrap_line(std::string_view line, size_t line_offset, uint16_t cols,
                               std::vector<Row>& out, Interrupt& in) const {
  // Décode la ligne logique en glyphes UTF-8, substituant tout caractère de
  // contrôle (ESC compris) par le caractère de remplacement AVANT le repli :
  // aucun octet capable de déplacer le curseur du terminal ne doit survivre
  // jusqu'à paint().
  struct Glyph {
    char32_t ch;
    int width;
    size_t offset;
  };
  std::vector<Glyph> glyphs;
  glyphs.reserve(line.size());
  size_t p = 0;
  while (p < line.size()) {
    char32_t cp = 0;
    const size_t used = utf8_decode(line, p, cp);
    const size_t offset = line_offset + p;
    if (is_control(cp)) cp = kReplacement;
    glyphs.push_back(Glyph{cp, char_width(cp), offset});
    p += used;

    // LE DÉCODAGE EST DÉJÀ UNE BOUCLE LONGUE (ruling T7-R3) : sur un
    // document d'une seule ligne, il parcourt le fichier ENTIER avant que le
    // repli n'ait commencé. Céder la main ici borne aussi tout ce qui suit :
    // le repli ne travaille jamais que sur les glyphes déjà décodés.
    in.poll();
    if (in.stopped()) break;
  }

  const size_t rows_before = out.size();
  const size_t n = glyphs.size();
  size_t i = 0;
  Row current;
  uint16_t width = 0;

  auto flush = [&]() {
    out.push_back(std::move(current));
    current = Row{};
    width = 0;
  };
  auto push_glyph = [&](const Glyph& g) {
    current.text += encode_utf8(g.ch);
    // LES COLONNES NE SONT ENREGISTRÉES QUE SI LE GLYPHE TIENT ENTIÈREMENT,
    // exactement la condition que paint() applique de son côté (`x + w >
    // cols_` -> il renonce à le dessiner). Un seul chemin arrive ici sans
    // que le glyphe tienne : la branche dégénérée ne flush() pas avant le
    // PREMIER glyphe d'une rangée, faute d'avoir quoi que ce soit à
    // flusher -- et cela n'est atteignable qu'à `cols == 1` face à un glyphe
    // pleine chasse. Sans ce garde, col_offset y prenait DEUX colonnes pour
    // une rangée d'UNE : source_at() désignait alors une cellule que paint()
    // laisse blanche -- sélectionnable et invisible -- et l'invariant annoncé
    // sur Row était faux là où il compte le plus.
    //
    // Largeur 0 (marque combinante) : n'occupe AUCUNE colonne, donc n'entre
    // dans col_offset à aucun titre -- render/cell.hpp documente que ce
    // modèle de cellule ne représente de toute façon pas les graphèmes
    // composés d'un point de code combinant.
    if (width + g.width <= cols) {
      for (int c = 0; c < g.width; ++c) current.col_offset.push_back(g.offset);
    }
    width = static_cast<uint16_t>(width + g.width);
  };

  while (i < n) {
    // LA COUTURE, AU GRAIN DU GLYPHE (ruling T7-R3). Le poll par LIGNE de
    // layout() ne se déclenche jamais sur un document sans aucun retour à la
    // ligne ; celui-ci se déclenche quoi qu'il arrive. Les deux granularités
    // sont complémentaires, jamais alternatives.
    in.poll();
    if (in.stopped()) break;

    if (glyphs[i].ch == U' ') {
      if (width == 0) { ++i; continue; }              // espace de tête supprimé
      if (width + 1 > cols) { flush(); continue; }     // l'espace de coupure disparaît ici
      push_glyph(glyphs[i]);
      ++i;
      continue;
    }

    // Étendue du MOT (suite de caractères non-espace) commençant à i.
    //
    // ⚠️ CETTE BOUCLE CONSULTE LA SOURCE, ELLE AUSSI (revue finale du jalon
    // 1, I2 de la tranche 2). Elle ne le faisait pas, et le commentaire du
    // cas dégénéré plus bas affirmait qu'elle n'en avait pas besoin, « déjà
    // bornée par le poll du décodage » -- c'était faux : le poll du décodage
    // borne la boucle DE DÉCODAGE, pas cette SECONDE traversée complète des
    // n glyphes. Mesuré : 61,0 ms sans une seule consultation, sur un
    // document de 32 Mio d'un seul mot, contre 3,5 ms sur le même document
    // coupé en lignes.
    size_t j = i;
    int word_width = 0;
    while (j < n && glyphs[j].ch != U' ') {
      word_width += glyphs[j].width;
      ++j;
      // PAR BLOCS, PAS PAR GLYPHE, et pour deux raisons : ce balayage ne
      // fait qu'additionner des largeurs déjà calculées, et une
      // consultation par glyphe changerait la CADENCE de tout le reste --
      // Interrupt ne consulte sa source qu'un passage sur kPollInterval,
      // donc des poll() ajoutés dans une boucle courte décaleraient les
      // consultations des boucles voisines. Un mot de trois lettres ne
      // consulte donc rien du tout ; un mot de 32 Mio consulte 8 192 fois.
      if ((j - i) % kScanChunk == 0) {
        in.poll();
        if (in.stopped()) break;
      }
    }
    // Le balayage a pu s'arrêter au milieu du mot : `word_width` et `j` sont
    // alors partiels. On ne s'en sert pas -- la ligne est abandonnée, comme
    // partout ailleurs dès que stopped() est vrai.
    if (in.stopped()) break;

    if (width + word_width <= cols) {
      // Le mot entier tient sur la rangée courante.
      for (size_t k = i; k < j; ++k) push_glyph(glyphs[k]);
      i = j;
    } else if (word_width <= cols) {
      // Ne tient pas ICI, mais tiendrait seul sur une rangée VIDE : on
      // brise AVANT le mot -- jamais au milieu -- puis on le reprend.
      flush();
    } else {
      // CAS DÉGÉNÉRÉ : le mot dépasse à lui seul la largeur du viewport.
      // Coupe caractère par caractère -- ne perd JAMAIS un caractère,
      // contrairement à un mot qu'on refuserait de rendre.
      //
      // `width > 0` GARDE le flush() : SANS elle, un glyphe seul plus
      // large que TOUT le viewport (un idéogramme dans un viewport d'une
      // colonne, par exemple) flush()ait une rangée `current` DÉJÀ VIDE --
      // trouvé en construisant, pour la campagne de mutation de la tâche 7,
      // le scénario d'un glyphe pleine chasse plus large que le viewport
      // entier (celui qui a mené à M18_wide_glyph_width_ignored_in_paint).
      // Cela insérait une rangée FANTÔME avant le glyphe lui-même : deux
      // rangées produites pour un document d'un seul caractère. Une rangée
      // déjà vide n'a rien à gagner à être « flushée ».
      for (size_t k = i; k < j; ++k) {
        // CHACUNE DES TROIS BOUCLES INTERNES CÈDE LA MAIN, et il a fallu la
        // revue finale pour que ce soit vrai. Celle du mot qui TIENT est
        // bornée par `cols` (au plus une largeur de viewport). Celle-ci peut
        // durer tout le document, et consulte donc à chaque glyphe. Et le
        // balayage d'étendue, juste au-dessus, consulte lui aussi désormais
        // -- ce commentaire affirmait qu'il n'en avait pas besoin, « déjà
        // borné par le poll du décodage », ce qui était FAUX : le poll du
        // décodage borne la boucle de décodage, jamais une SECONDE
        // traversée des mêmes glyphes.
        in.poll();
        if (in.stopped()) break;
        if (width > 0 && width + glyphs[k].width > cols) flush();
        push_glyph(glyphs[k]);
      }
      // Sortie prématurée comprise : le `while` extérieur reteste stopped()
      // au tour suivant et abandonne la ligne.
      i = j;
    }
  }

  // Une rangée par ligne logique AU MINIMUM (une ligne vide produit une
  // rangée vide) -- mais pas de rangée finale VIDE en trop quand la
  // dernière chose consommée était un espace de coupure déjà absorbé par un
  // flush() plus haut : `current` est alors vide ET une rangée a déjà été
  // pousée pour cette ligne.
  if (!current.text.empty() || out.size() == rows_before) {
    out.push_back(std::move(current));
  }
}

Halt PlainTextPage::layout(uint16_t cols, Interrupt& in) {
  cols_ = cols;
  rows_.clear();
  ++layout_count_;

  // GARDE-FOU : une largeur nulle ne doit ni boucler indéfiniment ni faire
  // planter le repli -- jamais mesuré par un test, mais un viewport de zéro
  // colonne n'est pas un cas que le reste du moteur exclut lui-même.
  const uint16_t safe_cols = cols == 0 ? 1 : cols;

  const size_t n = source_.size();
  size_t i = 0;
  while (true) {
    // Étendue [i, line_end) de la PROCHAINE ligne logique : \n la termine,
    // et un \r qui le précède immédiatement (CRLF) est retiré du contenu.
    //
    // ⚠️ CE BALAYAGE CÈDE LA MAIN, PAR BLOCS (revue finale, I2 de la tranche
    // 2). Il s'exécute AVANT tout poll de cette ligne : sur un document
    // d'un seul mot sans le moindre \n, il parcourait le fichier ENTIER
    // sans une consultation. Par blocs plutôt que par octet parce qu'il ne
    // fait qu'avancer un indice -- consulter une source std::function à
    // chaque octet coûterait plus que le balayage lui-même.
    size_t line_end = i;
    while (line_end < n && source_[line_end] != '\n') {
      const size_t fin_bloc = std::min(n, line_end + kScanChunk);
      while (line_end < fin_bloc && source_[line_end] != '\n') ++line_end;
      // SEULEMENT SI LE BALAYAGE CONTINUE AU-DELÀ DU BLOC : une ligne
      // ordinaire ne consulte rien, et un arrêt DÉJÀ ARMÉ laisse toujours
      // wrap_line() produire sa rangée vide (« au moins une rangée par
      // ligne logique », cas web_page_layout_stops_when_interrupted).
      if (line_end >= n || source_[line_end] == '\n') break;
      in.poll();
      if (in.stopped()) return Halt::Stopped;
    }
    size_t content_end = line_end;
    if (content_end > i && source_[content_end - 1] == '\r') --content_end;

    wrap_line(std::string_view(source_).substr(i, content_end - i), i, safe_cols, rows_, in);

    // LA COUTURE DE LA TÂCHE 6, APPELÉE POUR DE VRAI : layout() est le
    // premier appelant de production d'Interrupt::stopped(). CE poll-CI est
    // celui des LIGNES -- il borne un document fait de très nombreuses
    // lignes courtes. Celui de wrap_line() est celui des GLYPHES et borne le
    // cas inverse, une ligne unique très longue. Il faut LES DEUX : ni l'un
    // ni l'autre ne couvre la forme que l'autre attrape.
    in.poll();
    if (in.stopped()) return Halt::Stopped;

    if (line_end >= n) break;  // pas de \n final : la dernière ligne est déjà traitée
    i = line_end + 1;
    if (i >= n) break;  // \n final : pas de ligne vide fantôme après lui
  }
  return Halt::Done;
}

void PlainTextPage::paint(Grid& out, uint32_t scroll, uint16_t rows) const {
  out.cols = cols_;
  out.rows = rows;
  out.rows_data.clear();

  for (uint16_t y = 0; y < rows; ++y) {
    WireRow wr;
    wr.y = y;
    uint16_t x = 0;

    const size_t abs_row = static_cast<size_t>(scroll) + y;
    if (abs_row < rows_.size()) {
      const std::string& text = rows_[abs_row].text;
      size_t p = 0;
      while (p < text.size() && x < cols_) {
        char32_t cp = 0;
        const size_t used = utf8_decode(text, p, cp);
        p += used;
        const int w = char_width(cp);
        // Largeur 0 (marque combinante) : sautée, EXACTEMENT comme à la
        // construction de la rangée -- render/cell.hpp ne représente pas
        // les graphèmes composés d'un point de code combinant.
        if (w == 0) continue;
        if (x + w > cols_) break;  // garde-fou : déjà borné au layout
        push_cell(wr, cp, Color::def(), Color::def(), 0);
        x = static_cast<uint16_t>(x + w);
      }
    }

    // LA RANGÉE EST TOUJOURS PLEINE (même discipline que full_row(), dans
    // web/renderer/renderer.cpp) : une rangée courte laisserait le démon
    // deviner ce qu'il y a derrière. Vrai aussi au-delà de la fin du
    // document -- une rangée entièrement d'espaces, pas une rangée absente.
    for (; x < cols_; ++x) push_cell(wr, U' ', Color::def(), Color::def(), 0);

    out.rows_data.push_back(std::move(wr));
  }
}

uint32_t PlainTextPage::height() const { return static_cast<uint32_t>(rows_.size()); }

std::string PlainTextPage::text_in_range(SourcePos a, SourcePos b) const {
  size_t lo = std::min(a.offset, b.offset);
  size_t hi = std::max(a.offset, b.offset);
  hi = std::min(hi, source_.size());
  lo = std::min(lo, hi);
  return source_.substr(lo, hi - lo);
}

std::optional<SourcePos> PlainTextPage::source_at(uint16_t x, uint16_t y,
                                                 uint32_t scroll) const {
  const size_t abs_row = static_cast<size_t>(scroll) + y;
  if (abs_row >= rows_.size()) return std::nullopt;
  const Row& row = rows_[abs_row];
  if (x >= row.col_offset.size()) return std::nullopt;
  return SourcePos{row.col_offset[x]};
}

// LES TROIS REPLIS (tâche 11) : un fichier texte n'a ni lien, ni ancre, ni
// titre -- les inventer serait une devinette affichée comme un fait.
std::optional<Url> PlainTextPage::link_at(uint16_t, uint16_t, uint32_t) const {
  return std::nullopt;
}

std::optional<uint32_t> PlainTextPage::row_of_fragment(std::string_view) const {
  return std::nullopt;
}

std::string_view PlainTextPage::title() const { return {}; }

}  // namespace sshos::web
