#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "web/wire/wire.hpp"

namespace sshos::web {

// LE POINT D'ENTRÉE DU PROCESSUS MOTEUR.
//
// C'est une FONCTION de sshos_core, pas du code dans main.cpp, et la raison
// n'est pas cosmétique : CMakeLists retire main.cpp de la bibliothèque, donc
// rien de ce qui s'y trouve n'est atteignable par la suite de tests. DEUX
// défauts de redémarrage se sont déjà cachés exactement là (le budget
// d'attente d'une seconde, puis le compteur de redémarrages). Tout ce qui
// décide quelque chose doit vivre ailleurs. main.cpp n'a donc qu'une ligne :
// l'appel.
//
// `sock_fd` est le descripteur 3, posé par spawn_engine(). Rend le code de
// sortie du processus : 0 quand le démon a fermé proprement, non nul sinon.
int run_renderer(int sock_fd);

// `<données>/web-journal.log`, ou vide si on ne sait pas où -- le frère de
// `daemon_journal_path()` (src/daemon/journal.hpp), côté MOTEUR : c'est LUI
// qui ouvre ce journal, jamais le démon (voir le commentaire de
// run_renderer() dans renderer.cpp, §7 de la spec).
std::string web_journal_path();

// L'ÉTAT D'UN ONGLET, version bouchon. Il n'y a encore ni document, ni
// chargeur, ni mise en page : ce que le J1 doit prouver, c'est que le
// viewport, l'URL et les frappes traversent le tuyau dans les deux sens.
struct TabState {
  uint16_t cols = 0;
  uint16_t rows = 0;
  uint32_t seq = 0;
  uint32_t in_seq = 0;
  std::string url;
  std::string echo;
  bool dirty = false;

  // LE CRÉDIT : au plus UNE grille non acquittée par onglet. La première est
  // gratuite -- sans quoi rien ne démarrerait jamais.
  bool credit = true;
  // La dernière grille composée et pas encore émise. SUPERSÉDÉE, JAMAIS
  // PERDUE : un `optional` et non une file, parce qu'une file de grilles
  // complètes serait une file de repeints périmés.
  std::optional<Grid> pending;
  // LE NUMÉRO DE LA DERNIÈRE GRILLE ÉMISE : c'est lui, et LUI SEUL, qu'un
  // Credit doit citer pour rendre le crédit. Un Credit pour toute autre
  // séquence -- passée ou future -- ne débloque rien (voir la branche
  // Credit de RendererCore::feed()).
  uint32_t last_sent = 0;

  // LE DERNIER Status ÉMIS. Status voyage HORS du crédit de Grid (ronde de
  // correction 1, T4-R2) : `in_seq` est le seul signal de « le moteur
  // travaille encore » (tâche 11), et le lier au crédit d'une grille le
  // gèlerait pendant qu'il sert le plus -- l'utilisateur tape, rien ne
  // s'affiche encore faute de crédit, et la bande d'attente devrait
  // pourtant voir l'écho bouger. `optional`, pas un simple drapeau : c'est
  // la valeur elle-même qu'on compare pour n'émettre QUE sur changement
  // (voir `same_status()` dans renderer.cpp), jamais à chaque `feed()`.
  std::optional<Status> last_status;
};

// LE MOTEUR, ET IL EST PUR : ni descripteur, ni horloge, ni processus.
//
// C'est la même décision que pour vt::Screen, et pour la même raison : une
// machine à états sans entrées/sorties se pilote octet par octet depuis un
// test, se fuzze sans forker, et se rejoue depuis une seule graine. La boucle
// d'entrées/sorties, elle, tient en vingt lignes et ne décide de RIEN -- ce
// qui est exactement ce qu'on veut du seul endroit qu'aucun test unitaire ne
// peut atteindre.
class RendererCore {
 public:
  // Avale les octets venus du démon, rend ceux à lui renvoyer.
  [[nodiscard]] std::string feed(std::string_view bytes);

  // Le démon nous parle un protocole que nous ne connaissons pas. Définitif.
  [[nodiscard]] bool failed() const { return dec_.failed(); }

  const std::map<TabId, TabState>& tabs_for_tests() const { return tabs_; }

 private:
  ToEngineDecoder dec_;
  std::map<TabId, TabState> tabs_;
};

}  // namespace sshos::web
