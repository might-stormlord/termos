#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "input/events.hpp"
#include "render/cell.hpp"
#include "render/surface.hpp"

namespace sshos {

// LA BARRE D'URL, SOURIS D'ABORD (tache 10 du navigateur). MEME DISCIPLINE
// QUE ErrorBand (apps/browser/band.hpp), pour la meme raison : layout()
// calcule UNE FOIS, draw() et hit() relisent la MEME geometrie memorisee.
// Le 20 aout 2026, Modal dimensionnait son cadre pour ses boutons PAR
// DEFAUT alors que cancel_rect()/confirm_rect() se posaient a partir des
// libelles REELS -- zero cellule cliquable sur un bouton pourtant peint, et
// un clic a cote lancait l'autre. Cette classe ne re-derive jamais une
// geometrie a un endroit different de celui ou elle l'a calculee.
class UrlBar {
 public:
  enum class Hit { None, Text, Back, Forward, Reload, Stop };

  // ASCII_ONLY CHOISIT LE JEU DE GLYPHES DES BOUTONS Reload/Stop : le brief
  // exige un repli ASCII complet quand !profile.utf8. Pose au CONSTRUCTEUR
  // parce qu'il ne varie jamais pendant la vie d'une fenetre -- contrairement
  // a `loading`, qui varie a chaque trame et reste donc un parametre de
  // draw(). ⚠️ AUCUN APPELANT DE PRODUCTION ne le pose a `true` aujourd'hui :
  // voir la declaration complete dans urlbar.cpp (UrlBar::draw(), la branche
  // qui lit `ascii_only_`) pour le canal manquant, le cas jumeau et le
  // "teste mais inatteignable" -- pas repete ici pour ne pas en garder deux
  // versions a tenir d'accord.
  explicit UrlBar(bool ascii_only = false);

  // Geometrie PURE, sans effet de bord observable en dehors de ce qu'elle
  // memorise. Ne depend NI de `loading` NI de `ascii_only` : chaque glyphe
  // retenu (voir urlbar.cpp) occupe EXACTEMENT une cellule dans les deux
  // etats, donc aucune des deux informations ne change la largeur d'aucun
  // rectangle -- c'est ce qui permet a `layout(Rect)` de rester fidele a
  // l'interface du brief sans avoir besoin d'un parametre de plus.
  void layout(Rect row);

  // `loading` decide UNIQUEMENT quel glyphe (Reload ou Stop) occupe le
  // SEUL emplacement qui leur est commun -- jamais peints ensemble, jamais
  // un bouton qui ne fait rien (voir le cas ..._stop_is_absent_when_
  // nothing_is_loading). draw() MEMORISE ce choix (last_drawn_loading_,
  // mutable) pour que hit(), appele plus tard sur un evenement souris
  // separe, reponde d'apres ce qui est REELEMENT peint a l'ecran -- jamais
  // d'apres un etat qu'il devinerait de son cote.
  void draw(View v, std::string_view url, bool loading) const;

  // Coordonnees de la VUE, les memes que celles recues par draw().
  [[nodiscard]] Hit hit(int x, int y) const;

  // La saisie EN PLACE, sur le modele de la case [*] de la barre d'onglets
  // du terminal (apps/terminal.cpp, Mode::EditingPath) : un tampon simple,
  // Retour arriere retire un CARACTERE (pas un octet), Entree valide,
  // Echap annule sans rien laisser derriere elle.
  void begin_edit(std::string current);
  [[nodiscard]] bool editing() const;
  void on_key(const KeyEvent& k);

  // ANNULE L'EDITION EN COURS SANS RIEN SOUMETTRE -- EXACTEMENT l'effet de
  // Key::Escape, mais appelable directement depuis un clic. RULING T10-R1
  // (tache 10, revue) : WebApp::on_mouse() l'appelle EN PREMIER sur toute
  // pression, avant de router le clic -- meme regle que
  // Terminal::on_mouse()/commit_rename() (« un clic, ou qu'il soit, valide
  // le renommage en cours »), sauf qu'ICI le clic ANNULE plutot que de
  // valider : contrairement a un renommage (une simple etiquette), valider
  // une adresse a moitie tapee declencherait une VRAIE navigation
  // reseau/fichier -- un effet de bord trop lourd pour un clic qui ne
  // visait pas forcement a soumettre. Voir le rapport de la tache 10 pour
  // la discussion complete. Sans effet si `editing()` est deja faux.
  void cancel_edit();

  // nullopt tant que rien n'a ete soumis. L'APPEL VIDE LA VALEUR (comme un
  // std::exchange) : un second appel sans Entree entre-temps rend nullopt,
  // pour qu'un appelant qui interroge deux fois ne navigue pas deux fois
  // vers la meme adresse.
  [[nodiscard]] std::optional<std::string> take_submitted();

  // Position du curseur MATERIEL pendant l'edition, dans les coordonnees de
  // la View recue par draw() -- meme convention que Terminal::wants_cursor()
  // pour Mode::EditingPath : au bout de ce qu'on tape, jamais ailleurs, pour
  // qu'une saisie n'ait pas l'air d'une application figee. Rend false hors
  // edition ou avant tout layout().
  [[nodiscard]] bool cursor(Pos& out) const;

  // GEOMETRIE MEMORISEE, POUR LES TESTS -- meme motif que
  // ErrorBand::button_rect_for_tests().
  Rect back_rect_for_tests() const { return back_; }
  Rect forward_rect_for_tests() const { return forward_; }
  Rect reload_stop_rect_for_tests() const { return reload_stop_; }
  Rect text_rect_for_tests() const { return text_; }
  std::string_view edit_buffer_for_tests() const { return edit_buf_; }

 private:
  bool ascii_only_;

  Rect row_{};
  bool laid_out_ = false;

  Rect back_{};
  Rect forward_{};
  Rect reload_stop_{};
  Rect text_{};

  // MEMORISE PAR draw(), PAS PAR layout() : voir le commentaire de draw()
  // ci-dessus. `mutable` parce que peindre ne change aucune ENTREE de la
  // barre -- seulement ce qu'on retient d'avoir peint, pour qu'une
  // question posee ensuite (hit()) y reponde correctement.
  mutable bool last_drawn_loading_ = false;

  bool editing_ = false;
  std::string edit_buf_;
  // « TEXTE PRESELECTIONNE » (brief, tache 10) : un vrai navigateur
  // remplace toute l'adresse au premier caractere tape, plutot que de
  // l'allonger -- exactement le geste qui rend "cliquer puis taper une
  // adresse neuve" possible sans un Retour arriere prealable pour tout
  // effacer. Vrai juste apres begin_edit(), retombe au PREMIER Key::Char
  // ou Key::Backspace qui suit (voir on_key()) ; Entree/Echap n'ont pas
  // besoin d'y toucher, ils terminent l'edition de toute facon.
  bool all_selected_ = false;
  std::optional<std::string> submitted_;
};

}  // namespace sshos
