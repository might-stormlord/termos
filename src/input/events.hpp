#pragma once

#include <cstdint>
#include <string>
#include <variant>

namespace sshos {

// M1 : None veut dire « rien à rapporter ici » (molette, focus — court-
// circuités avant d'atteindre le répartiteur de touches). Unknown veut dire
// « une touche est arrivée, ce parseur ne sait pas laquelle » (octet final
// CSI ou code tilde absent des tables key_from_*). Les deux se confondaient
// avant ce correctif.
//
// ⚠️ CE QUI SUIT N'EST PLUS VRAI DEPUIS LA TÂCHE 9 BIS DU NAVIGATEUR, ET LE
// COMMENTAIRE MENTAIT AVANT D'ÊTRE CORRIGÉ ICI : `Key` -- ET `MouseAction`
// ci-dessous -- ne sont plus confinés à `src/input/*`. `apps/browser/browser.cpp`
// (`WebApp::on_key()`/`on_mouse()`) sérialise `k.key`/`m.action` en
// `web::KeyIn::key` (`uint16_t`) et `web::MouseIn::action` (`uint8_t`) sur le
// second protocole (`web/wire/wire.hpp`), et `web/renderer/renderer.cpp` les
// compare à des valeurs LITTÉRALES de ces deux énumérations
// (`Key::PgUp`/`PgDn`, `MouseAction::WheelUp`/`WheelDown`, voir les
// `static_assert` à côté de ces comparaisons) pour piloter le défilement du
// moteur web. INSÉRER OU RÉORDONNER UNE VALEUR DE L'UNE OU L'AUTRE DE CES
// DEUX ÉNUMÉRATIONS EST DONC UN CHANGEMENT CASSANT pour ce lien-là, même si
// `common/proto.*` (le protocole client<->démon, sur le réseau) n'en sait
// toujours rien -- ce sont deux liens différents, et celui du moteur web est
// local à la machine (`fork()`+`execve()` du même binaire), pas distant.
enum class Key : uint16_t {
  None, Unknown, Char, Enter, Tab, BackTab, Backspace, Escape,
  Up, Down, Left, Right, Home, End, PgUp, PgDn, Insert, Delete,
  F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
};

namespace mod {
inline constexpr uint8_t Shift = 1;
inline constexpr uint8_t Alt = 2;
inline constexpr uint8_t Ctrl = 4;
}  // namespace mod

struct KeyEvent {
  Key key = Key::None;
  char32_t ch = 0;   // valable seulement si key == Key::Char
  uint8_t mods = 0;
};

// TYPE SOUS-JACENT EXPLICITE, COMME `Key` CI-DESSUS ET POUR LA MÊME RAISON
// DEPUIS LA TÂCHE 9 BIS : ses valeurs numériques traversent elles aussi
// `web::MouseIn::action` (voir le commentaire de `Key` plus haut) -- un type
// implicite (`int` par défaut) n'aurait rien changé au comportement, mais un
// type EXPLICITE documente que la taille et la représentation sont désormais
// un contrat, pas un détail d'implémentation laissé au compilateur.
enum class MouseAction : uint8_t { Press, Release, Motion, WheelUp, WheelDown };

struct MouseEvent {
  MouseAction action = MouseAction::Press;
  uint8_t button = 0;
  int x = 0;  // 0-indexé
  int y = 0;
  uint8_t mods = 0;
};

// C2 : un collage au-delà du plafond interne est livré en plusieurs
// PasteEvent successifs plutôt que d'être tronqué ou de faire grossir la
// mémoire retenue sans limite (cf. src/input/parser.cpp). `complete` vaut
// false sur tous les fragments sauf le dernier, qui referme la séquence ;
// un appelant qui ignore ce champ reconstitue quand même tous les octets
// en les concaténant dans l'ordre — rien n'est perdu, seul le découpage en
// évènements change.
struct PasteEvent { std::string text; bool complete = true; };
struct FocusEvent { bool focused = false; };

using InputEvent = std::variant<KeyEvent, MouseEvent, PasteEvent, FocusEvent>;

}  // namespace sshos
