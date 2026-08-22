#include "web/renderer/renderer.hpp"

#include <unistd.h>

#include <cerrno>
#include <map>
#include <string>
#include <string_view>

#include "common/overloaded.hpp"
#include "common/paths.hpp"
#include "common/platform.hpp"
#include "daemon/journal.hpp"
#include "render/width.hpp"
#include "web/wire/wire.hpp"

namespace sshos::web {
namespace {

// Assemble une rangée en FUSIONNANT les plages identiques. Une plage par
// cellule serait correcte et coûterait 18 octets par colonne ; ce format
// existe justement pour ne pas le faire.
class RowBuilder {
 public:
  explicit RowBuilder(uint16_t y) { row_.y = y; }

  // ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI (campagne de la tâche 3,
  // M16_row_builder_never_merges_runs) : remplacer la condition ci-dessous
  // par `false` -- une plage par cellule au lieu d'une fusion -- ne change
  // NI le texte décodé (row_text développe les plages une par une) NI la
  // largeur totale (qui somme déjà `run.count`, fusionné ou non). Seule la
  // taille sur le fil change, et rien de ce jalon ne la mesure : c'est une
  // optimisation d'encodage, pas un comportement observable depuis
  // RendererCore::feed(). Inobservable par construction, donc laissée
  // survivante plutôt que couverte par un cas qui ne prouverait rien.
  void push(char32_t ch, Color fg, Color bg, uint16_t attrs) {
    if (!row_.runs.empty()) {
      WireRun& last = row_.runs.back();
      if (last.ch == ch && last.fg == fg && last.bg == bg && last.attrs == attrs &&
          last.count < 0xFFFF) {
        ++last.count;
        return;
      }
    }
    row_.runs.push_back(WireRun{ch, fg, bg, attrs, 1});
  }

  WireRow take() { return std::move(row_); }

 private:
  WireRow row_;
};

// Écrit `row_text` (ASCII) à partir de la colonne 0, puis complète la rangée
// avec des espaces jusqu'à `cols`. LA RANGÉE EST TOUJOURS PLEINE : une
// grille complète est ce que le §6.3 transporte, et une rangée courte
// laisserait à l'App le soin de deviner ce qu'il y a derrière.
WireRow full_row(uint16_t y, uint16_t cols, std::string_view row_text, Color fg, Color bg,
              uint16_t attrs) {
  RowBuilder b(y);
  uint16_t x = 0;
  for (char c : row_text) {
    if (x >= cols) break;
    b.push(static_cast<char32_t>(static_cast<unsigned char>(c)), fg, bg, attrs);
    ++x;
  }
  for (; x < cols; ++x) b.push(U' ', Color::def(), bg, 0);
  return b.take();
}

std::string to_decimal(unsigned v) {
  if (v == 0) return "0";
  std::string out;
  while (v > 0) {
    out.insert(out.begin(), static_cast<char>('0' + (v % 10)));
    v /= 10;
  }
  return out;
}

// APPELÉE UNIQUEMENT QUAND `st.cols` ET `st.rows` SONT NON NULS : c'est
// `RendererCore::feed()` qui tranche « pas de viewport connu, rien à
// peindre » -- une seconde garde ici serait un code qu'aucun appel ne peut
// plus jamais exercer, puisque compose() n'a pas d'autre appelant que cette
// boucle-là.
Grid compose(TabId tab, TabState& st) {
  Grid g;
  g.tab = tab;
  g.cols = st.cols;
  g.rows = st.rows;
  g.seq = ++st.seq;

  // Une bande inversée en tête : elle prouve à l'œil nu que ce qu'on voit
  // est peint par LE MOTEUR, pas par l'App.
  g.rows_data.push_back(
      full_row(0, st.cols, " moteur termos --web-renderer ", Color::def(), Color::def(),
            attr::Reverse));
  if (st.rows > 1) {
    g.rows_data.push_back(full_row(1, st.cols, st.url, Color::def(), Color::def(), 0));
  }
  if (st.rows > 3) {
    g.rows_data.push_back(full_row(3, st.cols, "frappes : " + st.echo, Color::def(),
                                Color::def(), 0));
  }
  if (st.rows > 5) {
    const std::string taille = to_decimal(st.cols) + " x " + to_decimal(st.rows);
    g.rows_data.push_back(full_row(5, st.cols, "viewport : " + taille, Color::def(),
                                Color::def(), attr::Dim));
  }
  return g;
}

bool write_all(int fd, std::string_view s) {
  size_t off = 0;
  while (off < s.size()) {
    const ssize_t n = ::write(fd, s.data() + off, s.size() - off);
    if (n > 0) { off += static_cast<size_t>(n); continue; }
    if (n < 0 && errno == EINTR) continue;
    return false;
  }
  return true;
}

// COMPARAISON LOCALE À CE FICHIER, PAS UN `operator==` SUR `web::Status` :
// ce type traverse le fil, et lui ajouter une égalité serait un changement
// de surface publique pour un besoin qui n'existe qu'ici (ronde de
// correction 1, T4-R2). `title` n'est comparé que par prudence -- elle vaut
// toujours "Navigateur" aujourd'hui (§6.5) -- pour ne pas dépendre de le
// savoir à cet endroit précis du fichier.
bool same_status(const Status& a, const Status& b) {
  return a.tab == b.tab && a.in_seq == b.in_seq && a.title == b.title && a.url == b.url;
}

}  // namespace

std::string RendererCore::feed(std::string_view bytes) {
  dec_.feed(bytes);

  while (const auto msg = dec_.next()) {
    // std::visit EXHAUSTIF, DANS LES DEUX PROCESSUS. Ajouter un message sans
    // le traiter ici ne compile pas. Ne JAMAIS y mettre de `default` ni de
    // surcharge `auto&&` : c'est la porte d'entrée du moteur, et le silence à
    // une porte d'entrée est ce qui a coûté vingt-quatre défauts à ce projet.
    std::visit(overloaded{
                   [&](const Open& m) { tabs_[m.tab]; },
                   [&](const Close& m) { tabs_.erase(m.tab); },
                   [&](const Navigate& m) {
                     TabState& st = tabs_[m.tab];
                     st.url = m.url;
                     st.dirty = true;
                   },
                   [&](const Viewport& m) {
                     TabState& st = tabs_[m.tab];
                     st.cols = m.cols;
                     st.rows = m.rows;
                     st.dirty = true;
                   },
                   [&](const KeyIn& m) {
                     TabState& st = tabs_[m.tab];
                     st.in_seq = m.in_seq;
                     if (m.ch >= 0x20 && m.ch < 0x7F && st.echo.size() < 64) {
                       st.echo += static_cast<char>(m.ch);
                     }
                     st.dirty = true;
                   },
                   [&](const MouseIn& m) { tabs_[m.tab].in_seq = m.in_seq; },
                   [&](const Credit& m) {
                     auto it = tabs_.find(m.tab);
                     // GARDE VÉRIFIÉE PAR CAMPAGNE DE MUTATION (M1) : la
                     // retirer « survit » à la suite filtrée en Release --
                     // sous ASan (build-debug), c'est un vrai
                     // stack-buffer-overflow (déréférencer tabs_.end()
                     // lit au-delà de l'objet `RendererCore`, voir
                     // web_renderer_ignores_a_credit_for_a_tab_it_never_opened).
                     // La campagne, qui ne compile qu'en Release, ne peut
                     // pas le voir ; le test, lui, le voit sous ASan.
                     if (it == tabs_.end()) return;
                     // ACQUITTÉE PAR NUMÉRO, jamais « la dernière ». Un
                     // crédit pour une trame qu'on n'a pas envoyée -- passée
                     // ou future -- ne débloque rien.
                     if (m.seq != it->second.last_sent) return;
                     it->second.credit = true;
                   },
                   [&](const Stop&) {},
               },
               *msg);
  }

  if (dec_.failed()) return {};

  std::string sortie;
  for (auto& [tab, st] : tabs_) {
    // PAS DE VIEWPORT CONNU ENCORE : rien à peindre, et le drapeau `dirty`
    // n'est PAS consommé -- une garde dans compose() seule ne suffirait pas,
    // puisque cette boucle composerait quand même une Grid vide (0 rangée,
    // mais structurellement valide) dès qu'une touche ou une navigation
    // arrive avant tout Viewport. `dirty` reste vrai pour que le premier
    // Viewport qui suit peigne bien tout ce qui s'est accumulé entre-temps
    // (URL, écho...), au lieu de le perdre.
    if (st.dirty && st.cols != 0 && st.rows != 0) {
      st.dirty = false;
      // ON COMPOSE TOUJOURS, même sans crédit : c'est la parade au piège du
      // minimisé. Ce qui est borné, c'est l'ÉMISSION, pas le travail.
      st.pending = compose(tab, st);
    }

    // Status HORS DU CRÉDIT DE Grid ET HORS DE LA GARDE DE VIEWPORT (ronde
    // de correction 2, T4-R4) : voir le commentaire de
    // `TabState::last_status`. Une PREMIÈRE version de ce bloc reprenait la
    // garde `cols != 0 && rows != 0` de Grid -- et c'était retomber dans la
    // même circularité que T4-R2 venait de retirer, rétrécie mais
    // atteignable : `WebApp::attach()` n'envoie jamais de Viewport lui-même
    // (seul `on_resize()` le fait, appelé seulement par la boucle de
    // composition -- ruling T3-R1), et cette boucle SAUTE les fenêtres
    // minimisées AVANT d'y arriver. Une fenêtre ouverte puis minimisée
    // avant le premier `render()` reste FOCALISÉE (`set_mode()` ne touche
    // pas `focused_`) : les frappes continueraient d'arriver, `in_seq`
    // avancerait, et un moteur parfaitement vivant serait observablement
    // silencieux tant qu'aucun Viewport ne serait jamais envoyé -- voir
    // web_renderer_reports_status_from_a_focused_but_never_painted_tab.
    // La raison qui garde Grid par la géométrie -- « une grille de zéro par
    // zéro n'est pas une grille, émettre avant de savoir la taille ferait
    // peindre à l'App une page qui n'a jamais existé » -- ne s'applique tout
    // simplement PAS à Status : il ne porte aucune géométrie, et ne peut
    // donc faire peindre personne. ÉMIS SEULEMENT SUR CHANGEMENT
    // (`same_status`) : sans ce filtre, un `feed()` sans rien de neuf
    // réémettrait le même Status à chaque appel, pour toujours -- voir
    // web_renderer_announces_a_tab_is_alive_before_any_viewport, qui épingle
    // qu'un `Open` seul, sans Viewport, n'émet qu'UN SEUL Status.
    {
      const Status maintenant{tab, st.in_seq, "Navigateur", st.url};
      if (!st.last_status.has_value() || !same_status(*st.last_status, maintenant)) {
        sortie += encode(FromEngine{maintenant});
        st.last_status = maintenant;
      }
    }

    if (!st.credit || !st.pending.has_value()) continue;
    st.credit = false;
    st.last_sent = st.pending->seq;
    sortie += encode(FromEngine{*st.pending});
    st.pending.reset();
  }
  return sortie;
}

std::string web_journal_path() {
  const std::string dir = user_data_dir();
  if (dir.empty()) return {};
  return dir + "/web-journal.log";
}

// LA BOUCLE, ET ELLE NE DÉCIDE DE RIEN. C'est le seul code de ce fichier
// qu'aucun test unitaire ne peut atteindre : il ne doit donc contenir aucune
// règle, aucun seuil, aucun compteur. Tout cela vit dans RendererCore.
int run_renderer(int sock_fd) {
  // LE MOTEUR OUVRE SON PROPRE JOURNAL, sur <données>/web-journal.log.
  //
  // CE QU'IL NE PEUT PAS DIRE EST CE QUI LE REND UTILE : un SIGKILL n'écrit
  // rien, par construction. Une vie qui commence par une ligne « démarrage »
  // et ne se termine par AUCUNE est donc la signature d'une mort brutale --
  // typiquement le tueur de mémoire, ce qui est exactement ce qu'on veut
  // savoir après avoir mis ce processus à oom_score_adj = +500.
  //
  // arm_crash_note() écrit une dernière ligne sur SIGSEGV/BUS/FPE/ABRT puis
  // relance le signal. ⚠️ Il NE TOUCHE PAS à un signal déjà pris en charge :
  // sous ASan/UBSan, le gestionnaire de la bibliothèque produit un rapport
  // bien plus riche, et l'écraser serait une perte sèche.
  RealPlatform plat;
  Journal journal(plat, web_journal_path());
  journal.note("demarrage pid=" + to_decimal(static_cast<unsigned>(::getpid())));
  arm_crash_note(journal.path());

  RendererCore core;
  char buf[64 * 1024];

  for (;;) {
    const ssize_t n = ::read(sock_fd, buf, sizeof buf);
    if (n == 0) return 0;  // le démon a fermé : sortie propre
    if (n < 0) {
      if (errno == EINTR) continue;
      return 1;
    }
    const std::string sortie = core.feed(std::string_view(buf, static_cast<size_t>(n)));
    if (core.failed()) return 2;  // le démon nous parle un protocole inconnu
    if (!sortie.empty() && !write_all(sock_fd, sortie)) return 1;
  }
}

}  // namespace sshos::web
