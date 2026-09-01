#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "common/framing.hpp"
#include "common/proto.hpp"   // pour l'assertion de plafond, rien d'autre
#include "render/cell.hpp"
#include "render/width.hpp"

namespace sshos::web {

// LE SECOND PROTOCOLE. Il n'est PAS une extension de sshos::Msg, et le §6.1
// de la spec navigateur donne quatre raisons vérifiables de ne rien ajouter
// là-bas. La plus courte : sur le lien client, Decoder parse un pair
// authentifié par SO_PEERCRED ; ici, le démon parse des octets produits par
// LE SEUL PROCESSUS DU SYSTÈME qui vient de digérer du HTML, du TLS et du
// JPEG venus d'Internet. C'est la frontière la plus sensible du projet.

using TabId = uint32_t;

// PLAFONDS RECALCULÉS, PAS COPIÉS. Pire cas : 500 x 500 cellules à 20 octets
// -> 5 Mio, arrondi à 8 pour la marge. C'est QUATRE FOIS SOUS le plafond du
// lien client (32 Mio) : le pair le moins fiable a le plafond le plus serré.
// Au passage, ces deux bornes ferment un trou que proto.hpp documente sans le
// combler (« aucune borne sur cols/rows elles-mêmes »).
inline constexpr uint16_t kMaxViewportCols = 500;
inline constexpr uint16_t kMaxViewportRows = 500;
inline constexpr size_t kMaxMessageBytes = 8ull * 1024 * 1024;
inline constexpr size_t kMaxBufferBytes =
    kMaxMessageBytes + kFrameHeaderSize + (1ull * 1024 * 1024);
inline constexpr size_t kMaxUrlBytes = 64u * 1024u;
inline constexpr size_t kMaxTitleBytes = 4u * 1024u;

// Les huit bits définis par attr:: (render/cell.hpp). Un bit hors masque est
// un refus, pas un masquage : le moteur est le MÊME BINAIRE que le démon, il
// n'a aucune raison légitime d'en poser un autre.
inline constexpr uint16_t kAttrMask = 0x00FF;

// ---------------------------------------------------------------- démon -> moteur
struct Open     { TabId tab = 0; };
struct Close    { TabId tab = 0; };
struct Navigate { TabId tab = 0; std::string url; };
struct Viewport { TabId tab = 0; uint16_t cols = 0; uint16_t rows = 0; };

// `in_seq` CROÎT À CHAQUE GESTE, et le moteur le renvoie dans Status. C'est
// le seul moyen de distinguer « le moteur travaille » -- ce qui est son droit
// (§7) -- de « le moteur ne répond plus aux gestes », qui ne l'est pas.
struct KeyIn  { TabId tab = 0; uint32_t in_seq = 0; uint16_t key = 0; char32_t ch = 0; uint8_t mods = 0; };
struct MouseIn{ TabId tab = 0; uint32_t in_seq = 0; uint8_t action = 0; uint8_t button = 0;
                uint16_t x = 0; uint16_t y = 0; uint8_t mods = 0; };

struct Credit { TabId tab = 0; uint32_t seq = 0; };
struct Stop   { TabId tab = 0; };

// RECULER / AVANCER (tâche 11). DEUX STRUCTS PLUTÔT QU'UN
// `HistoryGo{int32_t delta}` : le delta n'aurait que ±1 comme producteur,
// et un intervalle inatteignable est la même faute en plus petit.
struct HistoryBack    { TabId tab = 0; };
struct HistoryForward { TabId tab = 0; };

using ToEngine = std::variant<Open, Close, Navigate, Viewport, KeyIn, MouseIn, Credit, Stop,
                              HistoryBack, HistoryForward>;

// ---------------------------------------------------------------- moteur -> démon
// LA CELLULE DU FIL NE PORTE PAS `width`. View::put la recalcule par
// char_width et maintient l'invariant tête/continuation
// (render/surface.cpp). Un octet de moins, et surtout UNE SURFACE DE
// CONFIANCE DE MOINS : un moteur compromis ne peut pas corrompre la grille du
// bureau en mentant sur une largeur.
struct WireRun {
  char32_t ch = U' ';
  Color fg = Color::def();
  Color bg = Color::def();
  uint16_t attrs = 0;
  // `count` compte des RÉPÉTITIONS DU GLYPHE, pas des colonnes. Un glyphe
  // pleine chasse en couvre deux : la largeur réelle d'une plage vaut donc
  // char_width(ch) * count, et c'est cette valeur-là que le décodeur borne.
  // L'autre convention -- compter les colonnes -- obligerait à couper une
  // plage de kanjis en deux à chaque glyphe, pour rien.
  uint16_t count = 1;
};

struct WireRow {
  uint16_t y = 0;
  std::vector<WireRun> runs;
};

// UNE GRILLE COMPLÈTE, JAMAIS UN DIFF. Le démon possède déjà le seul diffeur
// du projet ; un second étage différentiel serait un état à garder
// synchronisé de part et d'autre d'une frontière faillible -- la forme exacte
// du seul gel silencieux et définitif que ce projet ait rencontré. Une grille
// pleine perdue est réparée par la suivante ; un diff perdu ne se répare
// jamais.
struct Grid {
  TabId tab = 0;
  uint32_t seq = 0;
  uint16_t cols = 0;
  uint16_t rows = 0;
  std::vector<WireRow> rows_data;
};

struct Status {
  TabId tab = 0;
  uint32_t in_seq = 0;  // le dernier in_seq TRAITÉ -- l'écho du §7
  std::string title;
  std::string url;
};

using FromEngine = std::variant<Grid, Status>;

std::string encode(const ToEngine& m);
std::string encode(const FromEngine& m);

// LES DEUX DÉCODEURS ÉCHOUENT SUR UN TAG INCONNU, à l'inverse exact de
// sshos::Decoder qui le saute. Ce n'est pas une incohérence à « réparer » :
// là-bas, un client et un démon peuvent avoir des âges différents et la
// compatibilité ascendante est voulue ; ici le moteur est TOUJOURS le même
// binaire que le démon qui l'a lancé, donc un tag inconnu veut dire « ce
// processus n'est pas celui que j'ai lancé ». Voir le §6.1 de la spec avant
// d'y toucher.
class ToEngineDecoder {
 public:
  void feed(std::string_view bytes) { frames_.feed(bytes); }
  [[nodiscard]] std::optional<ToEngine> next();
  [[nodiscard]] bool failed() const { return frames_.failed(); }

 private:
  FrameReader frames_{FrameLimits{kMaxMessageBytes, kMaxBufferBytes, kMaxBufferBytes}};
};

class FromEngineDecoder {
 public:
  void feed(std::string_view bytes) { frames_.feed(bytes); }
  [[nodiscard]] std::optional<FromEngine> next();
  [[nodiscard]] bool failed() const { return frames_.failed(); }

 private:
  FrameReader frames_{FrameLimits{kMaxMessageBytes, kMaxBufferBytes, kMaxBufferBytes}};
};

}  // namespace sshos::web
