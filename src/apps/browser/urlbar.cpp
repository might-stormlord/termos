#include "apps/browser/urlbar.hpp"

#include <algorithm>
#include <cstdint>

#include "common/utf8.hpp"
#include "render/width.hpp"

namespace sshos {
namespace {

// LES GLYPHES, chacun VERIFIE contre les tables kZero/kAmbiguous/kWide de
// render/width.cpp (voir le rapport de la tache 10) : aucun n'y figure,
// donc char_width() en rend 1 pour chacun, INCONDITIONNELLEMENT -- meme si
// set_ambiguous_wide(true) -- ce qui evite structurellement le piege du 19
// aout (U+2699, une emoji rendue sur une ou deux colonnes selon le
// terminal, qui decalait la barre d'onglets). `<`/`>` sont deja de l'ASCII
// pur et n'ont donc pas besoin de repli : seuls Reload et Stop en ont un.
constexpr char32_t kBackGlyph = U'<';
constexpr char32_t kForwardGlyph = U'>';
constexpr char32_t kReloadGlyphUtf8 = U'⟲';   // CLOCKWISE GAPPED CIRCLE ARROW
constexpr char32_t kReloadGlyphAscii = U'R';
constexpr char32_t kStopGlyphUtf8 = U'×';     // MULTIPLICATION SIGN
constexpr char32_t kStopGlyphAscii = U'X';

// Une saisie plus longue que ca n'apporte rien : meme raisonnement que
// kMaxPath dans apps/terminal.cpp -- borner la croissance d'une touche
// restee enfoncee, jamais laisser la session grossir sans fin.
constexpr size_t kMaxEditBytes = 2048;

}  // namespace

UrlBar::UrlBar(bool ascii_only) : ascii_only_(ascii_only) {}

void UrlBar::layout(Rect row) {
  row_ = row;
  laid_out_ = true;

  const int right_bound = row.x + row.w;
  int x = row.x;

  // CHAQUE BOUTON FAIT EXACTEMENT UNE CELLULE (voir les glyphes ci-dessus),
  // donc `place()` n'a JAMAIS besoin de connaitre `loading` ni
  // `ascii_only_` pour decider d'une largeur : la geometrie est identique
  // dans tous les etats, ce qui est precisement ce qui permet a layout()
  // de rester fidele a la signature du brief. Un bouton qui ne tient pas
  // garde son Rect{} par defaut (w == 0) -- NI DESSINE NI CLIQUABLE -- et
  // le curseur `x` NE BOUGE PAS dans ce cas : le suivant tente sa chance
  // dans la MEME fenetre plutot que de laisser un trou repousser tout le
  // reste (meme discipline que ErrorBand::layout(), band.cpp).
  auto place = [&](Rect& out) {
    if (x + 1 > right_bound) { out = Rect{}; return; }
    out = Rect{x, row.y, 1, 1};
    x += 2;   // le contenu (1) + une colonne d'ecart cosmetique
  };
  place(back_);
  place(forward_);
  place(reload_stop_);

  const int text_w = right_bound - x;
  text_ = text_w > 0 ? Rect{x, row.y, text_w, 1} : Rect{};
}

void UrlBar::draw(View v, std::string_view url, bool loading) const {
  // EQUIVALENCE DE MUTATION VERIFIEE ICI (campagne de la tache 10,
  // M1_draw_ignores_laid_out) : retirer cette garde survit A LA SUITE
  // ENTIERE (1539 cas, pas seulement le filtre browser_ -- reverifie a la
  // main pour cette declaration precise). C'est STRUCTUREL, exactement
  // comme M6_band_draw_ignores_laid_out (band.cpp, tache 5) : tant que
  // layout() n'a jamais tourne, back_/forward_/reload_stop_/text_ valent
  // tous Rect{} (w == h == 0, initialisation par defaut des membres) --
  // aucune methode autre que layout() ne les remplit -- donc v.fill(row_,
  // ...) avec row_ == Rect{} ne touche aucune cellule (bornes vides), et
  // chacun des quatre `if (rect.w > 0)` plus bas coupe court avant tout
  // v.put()/v.text(). Rien de tout cela ne peint quoi que ce soit, avec ou
  // sans le retour anticipe. La garde reste : elle DIT l'invariant a
  // l'endroit ou il compte, plutot que de le faire dependre d'un etat
  // initial qu'un futur constructeur pourrait changer sans le remarquer
  // (voir browser_urlbar_without_layout_is_inert, qui prouve le
  // comportement observable sans pour autant distinguer cette mutation-la
  // -- meme situation que browser_band_without_layout_is_inert face a sa
  // propre garde).
  if (!laid_out_) return;

  // MEMORISE ICI, PAS DANS layout() : voir le commentaire de l'en-tete.
  // `loading` est une entree de PEINTURE, hit() doit repondre d'apres ce
  // qui est REELLEMENT peint, pas d'apres un etat devine ailleurs.
  last_drawn_loading_ = loading;

  const Style barre{Color::def(), Color::def(), attr::Reverse};
  v.fill(row_, barre);

  // BACK/FORWARD : dessinés « grisés » -- l'App n'a AUCUN état
  // d'historique au J2 (les piles vivent dans le moteur, TabState), donc
  // elle ne sait pas si un retour est possible. L'aspect seul change, pas
  // la cliquabilite (voir browser_urlbar_back_and_forward_are_always_
  // clickable_even_without_history) : WebApp::on_mouse() envoie
  // web::HistoryBack/HistoryForward, et le moteur IGNORE le message sur
  // une pile vide (§13 de la spec du J2).
  const Style grise{Color::def(), Color::def(),
                    static_cast<uint16_t>(attr::Reverse | attr::Dim)};
  if (back_.w > 0) v.put(back_.x, back_.y, kBackGlyph, grise);
  if (forward_.w > 0) v.put(forward_.x, forward_.y, kForwardGlyph, grise);

  // RELOAD / STOP PARTAGENT LE MEME EMPLACEMENT : jamais peints ensemble,
  // jamais un bouton qui ne fait rien (le cas
  // browser_urlbar_stop_is_absent_when_nothing_is_loading et son
  // symetrique browser_urlbar_reload_is_absent_while_loading verifient
  // les deux sens).
  if (reload_stop_.w > 0) {
    const Style bouton{Color::def(), Color::def(),
                       static_cast<uint16_t>(attr::Reverse | attr::Bold)};
    // ORPHELINE DECLAREE -- LA BRANCHE `ascii_only_` (revue de la tache 10,
    // ruling T10-R2) : AUCUN DECLENCHEUR DE PRODUCTION AUJOURD'HUI.
    // `WebApp` construit toujours `urlbar_` avec la valeur par DEFAUT du
    // constructeur (`ascii_only = false`, voir browser.hpp) ; rien dans ce
    // depot ne construit jamais un `UrlBar(true)` hors des tests. La
    // BRANCHE MANQUANTE EST NOMMEE, pas juste constatee : `Session` connait
    // le profil reel du client (`session.cpp: out_.utf8`, lu par
    // `Session::border()`), mais NI `Host` (app/app.hpp) NI `HostImpl`
    // (daemon/host.hpp) n'exposent ce profil a une `App` -- ce canal n'a
    // JAMAIS EXISTE, pour AUCUNE application, depuis le jalon 4. LE CAS
    // JUMEAU, POUR LE PROUVER : `apps/files/files.cpp:264` code EXACTEMENT
    // le meme `Border::Unicode` en dur (`draw_context_menu()` ci-dessous,
    // browser.cpp, fait le meme choix pour la meme raison). Corriger ceci
    // demanderait d'etendre le contrat `App` partage par `Terminal`,
    // `Files` ET `Editor` -- une decision de jalon, pas un correctif de
    // barre d'URL a trois fichiers.
    //
    // ⚠️ TESTEE MAIS INATTEIGNABLE, ET C'EST LE DEFAUT SIGNATURE DE CE
    // PROJET DEGUISE EN REPLI : browser_urlbar_falls_back_to_ascii_
    // without_utf8 et browser_urlbar_glyphs_are_exactly_one_cell_wide_...
    // construisent un `UrlBar(true)` DIRECTEMENT, en contournant `WebApp`
    // -- ils prouvent que le CODE fonctionne, jamais qu'un utilisateur
    // reel peut l'atteindre. Ne pas lire l'existence de ces tests comme
    // une preuve que ce chemin est cable ; il ne l'est pas.
    const char32_t glyphe = loading
        ? (ascii_only_ ? kStopGlyphAscii : kStopGlyphUtf8)
        : (ascii_only_ ? kReloadGlyphAscii : kReloadGlyphUtf8);
    v.put(reload_stop_.x, reload_stop_.y, glyphe, bouton);
  }

  if (text_.w > 0) {
    const std::string_view affiche = editing_ ? std::string_view(edit_buf_) : url;
    v.text(text_.x, text_.y, elide_to_cells(affiche, text_.w, "..."), barre);
  }
}

UrlBar::Hit UrlBar::hit(int x, int y) const {
  // EQUIVALENCE DE MUTATION VERIFIEE ICI (campagne de la tache 10,
  // M2_hit_ignores_laid_out), meme raisonnement structurel que draw()
  // ci-dessus (et que M5_band_hit_ignores_laid_out, band.cpp, tache 5) :
  // retirer cette garde survit A LA SUITE ENTIERE (1539 cas), pas
  // seulement au filtre browser_. Tant que layout() n'a jamais tourne, les
  // quatre rectangles memorises valent Rect{} (w == 0), donc chacune des
  // quatre conditions `rect.w > 0 && rect.contains(...)` plus bas est deja
  // fausse et la fonction rendrait Hit::None de toute facon. Gardee pour
  // la meme raison que draw() : dire l'invariant, pas le deduire d'un etat
  // qu'aucune autre methode ne garantit.
  if (!laid_out_) return Hit::None;
  if (back_.w > 0 && back_.contains(x, y)) return Hit::Back;
  if (forward_.w > 0 && forward_.contains(x, y)) return Hit::Forward;
  if (reload_stop_.w > 0 && reload_stop_.contains(x, y)) {
    return last_drawn_loading_ ? Hit::Stop : Hit::Reload;
  }
  if (text_.w > 0 && text_.contains(x, y)) return Hit::Text;
  return Hit::None;
}

void UrlBar::begin_edit(std::string current) {
  editing_ = true;
  edit_buf_ = std::move(current);
  // TEXTE PRESELECTIONNE (brief) : le premier Key::Char ou Key::Backspace
  // qui suit remplace tout, au lieu de l'allonger -- voir on_key().
  all_selected_ = true;
  // UNE SAISIE QUI COMMENCE N'HERITE JAMAIS D'UNE SOUMISSION PRECEDENTE non
  // encore relevee : sans cette ligne, un appelant paresseux qui ouvrirait
  // une seconde edition avant d'avoir appele take_submitted() sur la
  // premiere retrouverait l'ancienne valeur a la place de la nouvelle.
  submitted_.reset();
}

bool UrlBar::editing() const { return editing_; }

void UrlBar::on_key(const KeyEvent& k) {
  // HORS EDITION, RIEN NE FAIT RIEN : la garde vit ICI, pas chez
  // l'appelant -- meme raison que Terminal::rename_key()/path_key() ne sont
  // appelees que dans le bon Mode, sauf qu'ici la classe se protege
  // elle-meme plutot que de compter sur la discipline de qui l'appelle.
  if (!editing_) return;

  switch (k.key) {
    case Key::Enter:
      submitted_ = edit_buf_;
      editing_ = false;
      edit_buf_.clear();
      return;
    case Key::Escape:
      // RIEN N'EST SOUMIS. Une saisie qu'on abandonne ne doit rien laisser
      // derriere elle, meme raison que Terminal::commit_path_edit() face a
      // Key::Escape.
      cancel_edit();
      return;
    case Key::Backspace: {
      // TEXTE PRESELECTIONNE : un Retour arriere sur une selection entiere
      // l'efface TOUTE ENTIERE, meme geste qu'un vrai navigateur -- pas
      // seulement son dernier caractere.
      if (all_selected_) {
        edit_buf_.clear();
        all_selected_ = false;
        return;
      }
      // Un CARACTERE, pas un octet : une URL peut porter de l'accentue
      // (IDN, chemin local...), et couper une sequence UTF-8 en deux
      // laisserait un demi-caractere dans le tampon.
      while (!edit_buf_.empty() &&
             (static_cast<unsigned char>(edit_buf_.back()) & 0xc0) == 0x80) {
        edit_buf_.pop_back();
      }
      if (!edit_buf_.empty()) edit_buf_.pop_back();
      return;
    }
    case Key::Char:
      // TEXTE PRESELECTIONNE : le PREMIER caractere tape REMPLACE tout
      // plutot que de l'allonger -- sans quoi cliquer la barre puis taper
      // une adresse neuve obligerait a d'abord tout effacer a la main.
      if (all_selected_) {
        edit_buf_.clear();
        all_selected_ = false;
      }
      if (edit_buf_.size() < kMaxEditBytes) edit_buf_ += encode_utf8(k.ch);
      return;
    default:
      // Tout le reste est AVALE : une fleche qui partirait au moteur
      // pendant qu'on tape une adresse deplacerait son curseur a l'aveugle
      // dans la page, meme raison que Terminal::rename_key().
      return;
  }
}

void UrlBar::cancel_edit() {
  editing_ = false;
  edit_buf_.clear();
  all_selected_ = false;
}

std::optional<std::string> UrlBar::take_submitted() {
  // UN std::exchange A LA MAIN : l'appel VIDE la valeur, pour qu'un second
  // appel sans Entree entre-deux ne resoumette jamais rien.
  std::optional<std::string> out = std::move(submitted_);
  submitted_.reset();
  return out;
}

bool UrlBar::cursor(Pos& out) const {
  if (!editing_ || !laid_out_ || text_.w <= 0) return false;
  // AU BOUT DE CE QU'ON TAPE, meme convention que
  // Terminal::wants_cursor()/Mode::EditingPath : une saisie sans curseur a
  // l'air d'une application figee. Borne a la derniere colonne du champ --
  // un tampon plus large que le champ ne doit jamais placer le curseur
  // hors de la View.
  const int x = text_.x + std::min(text_cells(edit_buf_), text_.w - 1);
  out = Pos{x, text_.y};
  return true;
}

}  // namespace sshos
