#include "web/renderer/renderer.hpp"

#include "web/engine/halt.hpp"
#include "web/engine/make_page.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "common/overloaded.hpp"
#include "common/paths.hpp"
#include "common/platform.hpp"
#include "daemon/journal.hpp"
#include "input/events.hpp"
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
//
// TOUJOURS UTILISÉE AUJOURD'HUI POUR LA PAGE VIDE (aucune navigation
// encore aboutie) : le contenu réel d'une page CHARGÉE, lui, est peint par
// `Page::paint()` -- voir compose() plus bas.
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

// Le nombre de rangées défilées par un cran de molette -- convention
// courante de terminal/navigateur, indépendante de la hauteur du viewport
// (contrairement à PgUp/PgDn, qui défilent d'une page entière).
constexpr int32_t kWheelScrollRows = 3;

// AJUSTE st.scroll de `delta` rangées (positif = vers le bas, négatif =
// vers le haut), BORNÉ au document -- JAMAIS de défilement au-delà de la
// dernière rangée utile, et jamais en-dessous de zéro. Rend vrai si
// `scroll` a réellement changé, pour que l'appelant ne marque `dirty` que
// lorsque quelque chose a vraiment bougé.
//
// NE TOUCHE JAMAIS À layout() : c'est la propriété qui décide de tout ce
// fichier (voir page.hpp) -- repeindre depuis une liste d'affichage déjà
// prête coûte environ 50 us, une mise en page complète environ 1 ms, et le
// budget de trame est 33 ms.
// LA DERNIÈRE RANGÉE À LAQUELLE LE DÉFILEMENT A ENCORE UN SENS. Une seule
// définition, lue par scroll_by() ET par clamp_scroll() : deux copies de
// cette formule auraient pu diverger sans qu'aucun avertissement ne le dise.
[[nodiscard]] uint32_t max_scroll_of(const TabState& st) {
  if (!st.page) return 0;
  const uint32_t height = st.page->height();
  return height > st.rows ? height - st.rows : 0;
}

// REBORNE st.scroll AU DOCUMENT TEL QU'IL EST MAINTENANT.
//
// NE REND RIEN, ET C'EST UNE DÉCISION (revue finale, N2). Elle rendait un
// `bool [[nodiscard]]` « la valeur a-t-elle bougé » que son unique appelant
// jetait par un `(void)` -- il pose `st.dirty = true` inconditionnellement à
// la ligne suivante, donc la réponse ne pouvait servir à personne. Un
// résultat que rien ne peut lire est exactement le défaut signature de ce
// projet, en miniature ; et un `[[nodiscard]]` qu'on désamorce par un
// `(void)` apprend au lecteur suivant que l'attribut est décoratif. Le
// contraste avec `scroll_by()` juste en dessous est voulu : celle-là rend un
// bool parce que ses appelants le LISENT (`bouge = scroll_by(...)`).
//
// APPELÉE APRÈS CHAQUE layout(), ET C'EST LE CORRECTIF (revue finale du
// jalon 1, I1 de la tranche 2) : st.scroll n'était borné que par
// scroll_by(), donc seulement par un geste de l'utilisateur. Or une mise en
// page déclenchée par un Viewport change height() sans que personne ne
// revérifie st.scroll -- et ÉLARGIR la fenêtre RACCOURCIT le document
// (moins de repli). Mesuré : 35 rangées à 10 colonnes, scroll à 30 (le max
// légitime), puis 200 colonnes -> 2 rangées, scroll toujours à 30 ->
// ÉCRAN ENTIÈREMENT BLANC, jusqu'à ce que l'utilisateur défile au hasard.
//
// C'est le geste EXACT du critère 3 du §14.5 (« Redimensionner : le texte
// se replie autrement »), et ce fichier énonce deux fois le principe qu'il
// enfreignait -- « JAMAIS UN ÉCRAN VIDE » et « jamais une grille absente ».
void clamp_scroll(TabState& st) {
  const uint32_t max_scroll = max_scroll_of(st);
  if (st.scroll > max_scroll) st.scroll = max_scroll;
}

[[nodiscard]] bool scroll_by(TabState& st, int32_t delta) {
  if (!st.page) return false;
  const uint32_t max_scroll = max_scroll_of(st);

  // ÉQUIVALENCE DE MUTATION DÉCLARÉE ICI (campagne de la tâche 9 bis,
  // M2/M3 : remplacer `>` par `>=`, ou `<` par `<=`) : survit à la suite
  // filtrée, et c'est DÉMONTRABLE, pas seulement faute d'avoir trouvé de
  // cas. `delta == 0` est le SEUL cas que ces deux mutations changent
  // (`>=`/`<=` ne diffèrent de `>`/`<` qu'à la frontière), et il n'est
  // atteignable QUE si `st.rows == 0` -- tous les appelants (KeyIn PgUp/
  // PgDn passent ±static_cast<int32_t>(st.rows), MouseIn passe
  // ±kWheelScrollRows, jamais 0 littéral). Deux faits ferment la boucle :
  // (1) à `delta == 0`, la branche `>=`/`<=` mutée calcule
  // `nouveau += 0` ou `nouveau -= 0` -- ARITHMÉTIQUEMENT IDENTIQUE à ne
  // rien faire (le comportement d'origine) ; (2) même si ce n'était pas le
  // cas, `st.rows == 0` empêche TOUT `compose()` de peindre quoi que ce
  // soit pour cet onglet (garde `st.cols != 0 && st.rows != 0` dans
  // `run()`), donc `st.scroll` ne serait de toute façon jamais observable
  // avant qu'un `Viewport` ultérieur ne rende `st.rows` non nul -- et ce
  // `Viewport`-là rend aussi `delta` non nul pour tout appel suivant.
  // Aucune entrée atteignable ne peut donc distinguer les deux formes.
  uint32_t nouveau = st.scroll;
  if (delta > 0) {
    nouveau += static_cast<uint32_t>(delta);
  } else if (delta < 0) {
    const uint32_t d = static_cast<uint32_t>(-delta);
    nouveau = (d > nouveau) ? 0 : nouveau - d;
  }
  if (nouveau > max_scroll) nouveau = max_scroll;

  if (nouveau == st.scroll) return false;
  st.scroll = nouveau;
  return true;
}

// LE VRAI compose() (tâche 9 bis) : peint la PAGE de l'onglet, pas une
// grille fixe. `st.page` peut être nullptr -- aucune navigation n'a encore
// abouti -- auquel cas une grille pleine mais VIDE est peinte : jamais une
// grille absente (même discipline que full_row ci-dessus), et ce n'est PAS
// le cas d'erreur que le brief interdit de laisser blanc (voir la branche
// Navigate de RendererCore::run() : une URL invalide ou un chargement en
// échec deviennent tous deux une PlainTextPage qui NOMME la raison, jamais
// nullptr).
//
// APPELÉE UNIQUEMENT QUAND `st.cols` ET `st.rows` SONT NON NULS : c'est
// `RendererCore::run()` qui tranche « pas de viewport connu, rien à
// peindre » -- une seconde garde ici serait un code qu'aucun appel ne peut
// plus jamais exercer, puisque compose() n'a pas d'autre appelant que cette
// boucle-là.
Grid compose(TabId tab, TabState& st) {
  Grid g;
  g.tab = tab;
  g.seq = ++st.seq;

  if (st.page) {
    st.page->paint(g, st.scroll, st.rows);
  } else {
    g.cols = st.cols;
    g.rows = st.rows;
    for (uint16_t y = 0; y < st.rows; ++y) {
      g.rows_data.push_back(full_row(y, st.cols, "", Color::def(), Color::def(), 0));
    }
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
// correction 1, T4-R2).
//
// ⚠️ `title` EST DISCRIMINANT, ET CE PARAGRAPHE DISAIT LE CONTRAIRE. Il
// écrivait « `title` n'est comparé que par prudence -- elle vaut toujours
// "Navigateur" aujourd'hui (§6.5) ». Deux choses fausses :
//   1. C'est faux DEPUIS LA MÊME TÂCHE que ce commentaire : `Status::title`
//      vient de `Page::title()`, plus bas dans ce fichier. Mesuré, deux
//      `Status` que SEUL `title` distingue : `{in_seq=0, "Navigateur", …}`
//      puis `{in_seq=0, "VRAI TITRE", …}`. Un mainteneur qui croyait la
//      prose et retirait `a.title == b.title` supprimait le second : la barre
//      de titre du bureau resterait « Navigateur » POUR TOUJOURS sur toute
//      page mise en page après son premier `Status` -- le défaut même que la
//      tâche 11 corrige.
//   2. Le §6.5 de la spec maîtresse NE PORTE PAS cette proposition : il
//      s'intitule « Le chrome appartient à l'`App`, dans le démon » et parle
//      de barres cliquables quand le moteur est mort. Il ne mentionne aucun
//      titre. Même famille que la citation inventée retirée à la tâche 12
//      (« chrome qui ne ment jamais », attribuée au §7) : une proposition
//      habillée d'un numéro de section qui ne la contient pas.
// Cas : web_renderer_a_status_that_differs_only_by_its_title_is_sent.
bool same_status(const Status& a, const Status& b) {
  return a.tab == b.tab && a.in_seq == b.in_seq && a.title == b.title && a.url == b.url;
}

// VRAI si `a` et `b` désignent le MÊME document et ne diffèrent que par
// leur fragment. Écrite champ par champ : Url n'a pas d'operator==, et lui
// en donner un serait une surface publique pour un besoin qui n'existe
// qu'ici (même argument que same_status() ci-dessus, ronde de correction 1,
// T4-R2).
bool same_document(const Url& a, const Url& b) {
  return a.scheme == b.scheme && a.username == b.username && a.password == b.password &&
         a.host == b.host && a.port == b.port && a.path == b.path && a.query == b.query &&
         a.has_host == b.has_host && a.has_query == b.has_query;
}

// VRAI si `a` et `b` sont EXACTEMENT la même URL, fragment compris --
// same_document() ci-dessus l'omet délibérément (c'est toute sa raison
// d'être pour la règle du fragment, §12.2). Celle-ci sert un besoin
// différent : DISTINGUER UN RECHARGEMENT D'UNE VRAIE NAVIGATION dans la
// branche Navigate (voir son commentaire, tour de correction 1). Champ par
// champ pour la même raison que same_document() : pas d'operator== sur Url.
bool same_url(const Url& a, const Url& b) {
  return same_document(a, b) && a.has_fragment == b.has_fragment && a.fragment == b.fragment;
}

// TRONQUE À kMaxTitleBytes SUR UNE FRONTIÈRE UTF-8.
// ⚠️ CE N'EST PAS DE L'HYGIÈNE : FromEngineDecoder REFUSE un titre plus
// long et pose frames_.fail() -- DANS LE DÉMON, qui en conclut que « ce
// processus n'est pas celui que j'ai lancé ». Une page hostile de 1 Mio de
// <title> tuerait donc le moteur. Et la frontière UTF-8 compte : un demi
// « é » deviendrait U+FFFD dans la barre d'état du bureau.
std::string clamp_title(std::string_view t) {
  if (t.size() <= kMaxTitleBytes) return std::string(t);
  size_t n = kMaxTitleBytes;
  while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
  return std::string(t.substr(0, n));
}

// LANCE UN CHARGEMENT VERS `dest` SANS TOUCHER AUX PILES D'HISTORIQUE :
// celles-ci sont la responsabilité de l'APPELANT, et c'est ce qui permet à
// HistoryBack d'emprunter exactement le même chemin que Navigate sans
// qu'un « reculer » ne s'empile lui-même -- le rond classique.
// `affiche` est ce que la barre d'URL montrera : la chaîne TAPÉE pour un
// Navigate (inchangé depuis le J1), la forme sérialisée pour un lien ou un
// retour, qui n'ont pas de chaîne tapée.
//
// ⚠️ LA GARDE DE LONGUEUR VIT ICI, ET C'EST LE POINT QUI COMPTE. Elle vivait
// dans `activate_link()` SEULEMENT ; `HistoryBack` et `HistoryForward`
// écrivaient le MÊME champ par le MÊME chemin sans elle. Or `Url::serialize()`
// POURCENT-ENCODE : une URL ACCEPTÉE par le fil (<= kMaxUrlBytes, garde de
// wire.cpp:144) peut resérialiser jusqu'à TROIS FOIS plus long. Mesuré par la
// revue finale : une `data:` de texte accentué de 48 015 octets tapée dans la
// barre passe le décodeur, et `back[0].serialize()` fait 144 015 octets ; le
// moteur émet alors un `Status` que `FromEngineDecoder` (wire.cpp:258)
// REFUSE, `FrameReader::failed_` n'est jamais remis à faux (framing.cpp:11),
// et `browser.cpp:684` conclut par `::kill(-engine_.pid, SIGKILL)` avec
// « le moteur a envoye n'importe quoi ». **Un clic sur `<` tuait le moteur.**
//
// Poser la garde sur le CHEMIN COMMUN plutôt que sur l'un de ses trois
// appelants est ce qui la rend vraie pour le quatrième : la règle est « rien
// n'entre dans `st.url` que le pair puisse refuser », et elle appartient à
// l'écrivain de `st.url`, pas à chacun de ses appelants.
// Cas : web_renderer_a_history_entry_too_long_to_send_never_reaches_the_wire.
void start_load(TabState& st, Loader& loader, Interrupt& in, const Url& dest,
                std::string affiche) {
  if (affiche.size() > kMaxUrlBytes) {
    if (st.pending_request) {
      loader.cancel(*st.pending_request);
      st.pending_request.reset();
    }
    in.reset();
    st.page = std::make_unique<PlainTextPage>("URL invalide : lien trop long");
    st.scroll = 0;
    st.needs_layout = true;
    st.dirty = true;
    return;
  }
  if (st.pending_request) {
    loader.cancel(*st.pending_request);
    st.pending_request.reset();
  }
  in.reset();
  st.current_url = dest;
  st.url = std::move(affiche);
  st.pending_request = loader.start(Request{dest});
  st.dirty = true;
}

// APPLIQUE UN FRAGMENT SUR UNE PAGE DÉJÀ MISE EN PAGE.
// §13 : introuvable -> scroll = 0, JAMAIS une page vide.
void apply_fragment(TabState& st, std::string_view id) {
  // ⚠️ UN FRAGMENT VIDE DÉSIGNE LE HAUT DU DOCUMENT, JAMAIS UN ÉLÉMENT.
  // `...#` (fragment présent mais vide) et le clic sur un lien vers soi-même
  // appellent tous deux ce chemin avec la chaîne vide ; `element_by_id("")`
  // cherchait alors la clé vide dans la table, que `Mutation::set_attr()`
  // enregistre SANS GARDE pour un `id=""`. Mesuré : sur une page portant un
  // `<p id="">`, `...#` défilait à 80 au lieu de 0. Le §13 (« Fragment
  // introuvable : scroll = 0 ») et la convention HTML veulent zéro.
  if (id.empty()) {
    st.scroll = 0;
    clamp_scroll(st);
    return;
  }
  const std::optional<uint32_t> y = st.page ? st.page->row_of_fragment(id) : std::nullopt;
  st.scroll = y.value_or(0);
  clamp_scroll(st);
}

// L'ACTIVATION D'UN LIEN. Elle SEULE porte la règle du fragment.
void activate_link(TabState& st, Loader& loader, Interrupt& in, const Url& dest) {
  const std::string serialisee = dest.serialize();
  // ⚠️ LA GARDE DE LONGUEUR N'EST PLUS ICI : elle est descendue dans
  // `start_load()`, le seul écrivain de `st.url`, parce qu'`HistoryBack` et
  // `HistoryForward` écrivent le même champ par le même chemin et ne
  // l'avaient pas. La garder EN PLUS ici serait une seconde autorité sur le
  // même fait -- et le chemin « même document » ci-dessous, qui n'appelle PAS
  // start_load(), a le sien juste en dessous.
  if (serialisee.size() > kMaxUrlBytes) {
    st.page = std::make_unique<PlainTextPage>("URL invalide : lien trop long");
    st.scroll = 0;
    st.needs_layout = true;
    st.dirty = true;
    return;
  }
  // ⚠️ TÂCHE 12 -- LE MÊME ARGUMENT QUE LA BRANCHE Navigate, SUR L'AUTRE
  // CHEMIN. Le tour de correction 1 de la tâche 11 a câblé `same_url()` dans
  // `Navigate` SEULEMENT ; ici, `back` était poussée INCONDITIONNELLEMENT.
  // Un clic sur un lien qui pointe vers l'URL DÉJÀ affichée -- fragment
  // compris -- empilait donc un doublon de la page courante, et le `<` qui
  // suit RECHARGEAIT LA MÊME PAGE au lieu de revenir : rien ne bouge à
  // l'écran, et il faut cliquer deux fois. C'est le symptôme que le tour de
  // correction 1 croyait avoir fermé, resté ouvert sur le chemin du clic.
  // ⚠️ `same_url()`, PAS `same_document()` : un lien vers une ANCRE
  // DIFFÉRENTE du même document DOIT empiler (§12.2 de la spec du jalon 2 :
  // « Un lien qui ne diffère de l'URL courante QUE par son fragment... empile
  // une entrée d'historique »). Seule une URL rigoureusement identique est un
  // non-événement. Cas :
  // web_renderer_clicking_a_link_to_the_current_url_does_not_duplicate_the_history_entry
  // et web_renderer_clicking_a_fragment_link_to_a_different_anchor_still_pushes_history,
  // qui garde l'autre moitié.
  if (!st.current_url || !same_url(*st.current_url, dest)) {
    if (st.current_url) st.back.push_back(*st.current_url);
    // UNE NAVIGATION NEUVE OUBLIE « AVANCER » -- restreint au même `if`, pour
    // la même raison que dans `Navigate` : un lien vers soi-même ne quitte
    // rien, donc il n'invalide aucune pile « avancer » légitime.
    st.forward.clear();
  }

  // ⚠️ LA RÈGLE DU FRAGMENT NE VIT QUE SUR CE CHEMIN, ET PAS SUR CELUI DE
  // `Navigate`. reload_page() (apps/browser/browser.cpp) envoie un
  // Navigate avec la MÊME chaîne url_ : une règle « même document -> ne
  // recharge pas » posée là casserait [Recharger] et F5 dès que l'URL
  // courante porte un fragment. Un Navigate recharge donc TOUJOURS, et le
  // fragment s'applique après le chargement, par st.pending_fragment.
  if (st.current_url && st.page && same_document(*st.current_url, dest)) {
    st.current_url = dest;
    st.url = serialisee;
    apply_fragment(st, dest.has_fragment ? std::string_view(dest.fragment) : std::string_view());
    st.dirty = true;
    return;
  }
  start_load(st, loader, in, dest, serialisee);
}

// UNE TRAVERSÉE D'HISTORIQUE -- `<` OU `>`. Les piles ont DÉJÀ été bougées par
// l'appelant ; ici, on ne fait que rejoindre `dest`.
//
// ⚠️ ELLE PORTE LA RÈGLE « MÊME DOCUMENT », QUE LE CHEMIN DU RETOUR N'AVAIT
// PAS. `activate_link()` la tient depuis la tâche 11 ; les deux branches
// d'historique appelaient `start_load()` inconditionnellement. Un `<` entre
// deux ancres du MÊME fichier RELISAIT donc le fichier sur le disque et
// réanalysait tout l'arbre -- prouvé en réécrivant le fichier entre l'aller et
// le retour : le retour affichait le NOUVEAU contenu, et le retour après
// effacement affichait « Erreur : impossible d'ouvrir ». C'est exactement le
// coût que le §12.2 refuse pour l'ALLER (« un aller-retour complet pour un
// déplacement de curseur »), omis sur sa marche arrière. Au J3, ce serait
// l'état DOM/JS de la page jeté en silence à chaque `<` entre deux ancres.
// Cas : web_renderer_going_back_between_two_anchors_does_not_reload.
void traverse_history(TabState& st, Loader& loader, Interrupt& in, const Url& dest) {
  if (st.current_url && st.page && same_document(*st.current_url, dest)) {
    const std::string serialisee = dest.serialize();
    if (serialisee.size() > kMaxUrlBytes) {
      st.page = std::make_unique<PlainTextPage>("URL invalide : lien trop long");
      st.scroll = 0;
      st.needs_layout = true;
      st.dirty = true;
      return;
    }
    st.current_url = dest;
    st.url = serialisee;
    apply_fragment(st, dest.has_fragment ? std::string_view(dest.fragment) : std::string_view());
    st.dirty = true;
    return;
  }
  start_load(st, loader, in, dest, dest.serialize());
}

// APPLIQUE une réponse de Loader à l'onglet qui l'attendait, si un tel
// onglet existe encore -- il peut avoir été fermé (Close) ou avoir déjà
// navigué ailleurs (auquel cas Loader::cancel() a déjà retiré cette
// requête de la file, et cette réponse-ci ne devrait même pas exister ;
// l'absence de correspondance reste gérée ici par prudence, sans jamais
// planter). `resp.error` EST peinte, jamais avalée : voir le commentaire
// de la branche Navigate plus bas -- une page qui échoue DOIT dire
// pourquoi.
void apply_response(std::map<TabId, TabState>& tabs, const Response& resp) {
  for (auto& [tab, st] : tabs) {
    if (!st.pending_request || *st.pending_request != resp.id) continue;
    (void)tab;
    st.pending_request.reset();
    // LE BRANCHEMENT. `st.current_url` est l'URL DEMANDÉE, et c'est la base du
    // document : les deux sont égales au J2 (aucune redirection) et divergeront
    // au J5a, où `Response` gagnera `final_url`.
    const Url base = st.current_url.value_or(Url{});
    st.page = make_page(resp, base);
    st.scroll = 0;
    // ⚠️ ARMÉ, PAS APPLIQUÉ : la correspondance décalage -> rangée n'existe
    // pas encore, la page n'a pas été mise en page. L'appliquer ici
    // donnerait toujours zéro.
    st.pending_fragment.reset();
    if (st.current_url && st.current_url->has_fragment) {
      st.pending_fragment = st.current_url->fragment;
    }
    st.needs_layout = true;
    return;
  }
}

}  // namespace

bool RendererCore::pump(int fd) {
  bool vu_stop = false;
  for (;;) {
    char buf[4096];
    const ssize_t n = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT);
    if (n > 0) {
      dec_.feed(std::string_view(buf, static_cast<size_t>(n)));
      while (const auto msg = dec_.next()) {
        if (std::holds_alternative<Stop>(*msg)) vu_stop = true;
        inbox_.push_back(std::move(*msg));
      }
      if (dec_.failed()) return true;  // protocole félon : autant s'arrêter vite
      continue;                        // peut-être encore quelque chose à lire
    }
    if (n == 0) {
      pair_ferme_ = true;  // DÉFINITIF : recv() rendra zéro pour toujours
      return true;         // le démon a fermé : rien d'utile ne peut plus arriver
    }
    if (n < 0 && errno == EINTR) continue;
    return vu_stop;  // EAGAIN/EWOULDBLOCK, ou une autre erreur : rien de plus à lire
  }
}

std::string RendererCore::feed(std::string_view bytes) {
  dec_.feed(bytes);
  while (const auto msg = dec_.next()) inbox_.push_back(*msg);
  if (dec_.failed()) return {};
  return run();
}

std::string RendererCore::run() {
  // LA BOUCLE UNIQUE : traite `inbox_` en priorité, puis les réponses de
  // Loader déjà prêtes, puis les mises en page en attente -- et reprend au
  // sommet dès que l'une de ces trois choses en produit une autre, jusqu'à
  // ce qu'il n'y ait plus RIEN à faire. C'est cette répétition qui rend
  // "traité après, pas au milieu" vrai même à l'intérieur d'un seul appel :
  // un message ajouté à `inbox_` par pump() PENDANT un layout() long n'est
  // vu qu'après que ce layout() a rendu la main, jamais pendant lui, mais
  // il est bien vu ICI, dans ce même run(), dès que ce layout() revient
  // (voir web_renderer_a_navigate_arriving_during_a_long_layout_is_handled_after_it).
  for (;;) {
    if (!inbox_.empty()) {
      const ToEngine msg = std::move(inbox_.front());
      inbox_.pop_front();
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

                       // UNE SECONDE NAVIGATION ANNULE LA PREMIÈRE, PAS
                       // EMPILÉE : PREMIER APPELANT DE PRODUCTION de
                       // Loader::cancel() (tâche 9 bis).
                       if (st.pending_request) {
                         loader_.cancel(*st.pending_request);
                         st.pending_request.reset();
                       }
                       // ENTRE DEUX NAVIGATIONS (Interrupt::reset()) :
                       // sans cet appel, un Stop encore armé par la
                       // navigation PRÉCÉDENTE interromprait celle-ci
                       // avant sa toute première ligne.
                       interrupt_->reset();

                       const std::optional<Url> parsed = parse_url(
                           m.url, st.current_url ? &*st.current_url : nullptr);
                       if (!parsed) {
                         // JAMAIS UN ÉCRAN VIDE : une URL invalide peint
                         // une page qui le DIT (même argument que la
                         // bande d'erreur de la tâche 5).
                         st.page = std::make_unique<PlainTextPage>("URL invalide : " + m.url);
                         st.scroll = 0;
                         st.needs_layout = true;
                         return;
                       }
                       // LA COPIE EST PRISE AVANT L'AFFECTATION, et elle
                       // est NOMMÉE : sans elle, la lecture du bloc
                       // dépendrait de l'ordre de deux lignes voisines, ce
                       // qui est exactement comment un empilement finit
                       // par pousser l'URL d'ARRIVÉE au lieu de celle de
                       // DÉPART.
                       const std::optional<Url> avant_ce_saut = st.current_url;
                       st.current_url = *parsed;
                       // UN RECHARGEMENT (F5, [Recharger]) NE TOUCHE PAS À
                       // L'HISTORIQUE (DIVERGENCE DÉCLARÉE, tour de
                       // correction 1) : reload_page() envoie un Navigate
                       // avec la MÊME chaîne url_, qui reparse ICI vers la
                       // MÊME Url que `avant_ce_saut`. Empiler quand même
                       // poussait un DOUBLON de la page courante sur
                       // `back` -- observé : back.size() == 2 après un
                       // seul rechargement, et un premier HistoryBack ne
                       // faisait alors que RECHARGER LA MÊME PAGE (rien ne
                       // bouge à l'écran), sur un jalon « souris d'abord »
                       // où ce que fait ce bouton est le produit. `<`
                       // devait être cliqué DEUX FOIS pour revenir en
                       // arrière. Cas :
                       // web_renderer_reloading_does_not_duplicate_the_history_entry.
                       //
                       // ⚠️ CE QUI JUSTIFIE CETTE DIVERGENCE, ET CE QUI NE LA
                       // JUSTIFIE PAS (tâche 12). AUCUNE SECTION D'AUCUNE
                       // SPEC NE PRESCRIT QU'UN RECHARGEMENT ÉPARGNE
                       // L'HISTORIQUE : le §12.3 du jalon 2 dit littéralement
                       // l'inverse (« alimentée par Navigate ET par
                       // l'activation d'un <a href> », sans exception). Ce
                       // qui tient ce choix, ce sont (1) la mesure --
                       // back.size() == 2 après un seul F5, et le cas nommé
                       // ci-dessus qui échoue sans cette garde -- et (2) UN
                       // JUGEMENT DE CONCEPTION ASSUMÉ : sur un jalon
                       // « souris d'abord », un « < » qui ne recule pas est
                       // un défaut de produit. Rien de plus.
                       // ⚠️ LE RAPPORT DE LA TÂCHE 11 INVOQUAIT ICI UN
                       // PRINCIPE « CHROME QUI NE MENT JAMAIS » ATTRIBUÉ AU
                       // §7 DE LA SPEC MAÎTRESSE. IL N'EXISTE PAS : le §7 ne
                       // parle que du redémarrage automatique du processus
                       // moteur après un crash, et la formule est absente des
                       // deux specs comme de docs/REPRISE-NAVIGATEUR.md
                       // (vérifié, recherche insensible aux retours à la
                       // ligne). Une extrapolation habillée en référence --
                       // la citation est retirée, le fond reste.
                       //
                       // ⚠️ CE N'EST PAS same_document() : celle-là ignore
                       // le fragment par construction (§12.2), et une
                       // navigation tapée vers UNIQUEMENT un fragment
                       // différent doit rester une VRAIE entrée
                       // d'historique sur ce chemin -- seul activate_link()
                       // (le clic sur un lien) a la règle « même document
                       // -> ne recharge pas ». same_url() compare tout,
                       // fragment compris : SEULE une URL rigoureusement
                       // IDENTIQUE est un rechargement.
                       if (!avant_ce_saut || !same_url(*avant_ce_saut, *parsed)) {
                         if (avant_ce_saut) st.back.push_back(*avant_ce_saut);
                         // UNE NAVIGATION NEUVE OUBLIE « AVANCER » : sans
                         // ça, le bouton mènerait quelque part que
                         // l'utilisateur n'a jamais visité DEPUIS cette
                         // page-ci. RESTREINT AU MÊME `if`, POUR LA MÊME
                         // RAISON QUE LE PUSH CI-DESSUS : un rechargement
                         // ne doit pas non plus effacer une pile "avancer"
                         // légitime -- rien n'a été quitté.
                         st.forward.clear();
                       }
                       st.pending_request = loader_.start(Request{*parsed});
                     },
                     [&](const Viewport& m) {
                       TabState& st = tabs_[m.tab];
                       const bool largeur_a_change = st.cols != m.cols;
                       st.cols = m.cols;
                       st.rows = m.rows;
                       st.dirty = true;
                       // « Viewport -> layout à nouveau » (la largeur a
                       // changé) : la HAUTEUR seule ne relance jamais la
                       // mise en page, seule paint() en tient compte.
                       if (largeur_a_change && st.page) st.needs_layout = true;
                     },
                     [&](const KeyIn& m) {
                       TabState& st = tabs_[m.tab];
                       st.in_seq = m.in_seq;
                       // PgUp/PgDn DÉFILENT, ET NE RELAYOUTENT JAMAIS
                       // (critère 4 du §14.5) : scroll_by() ne touche
                       // qu'à st.scroll.
                       //
                       // GARDE-FOU DE PORTABILITÉ DU FIL (ruling T9bis-R3) :
                       // `m.key` traverse `web::KeyIn::key` (un `uint16_t` NU,
                       // voir wire.hpp) depuis `WebApp::on_key()`
                       // (apps/browser/browser.cpp), qui sérialise
                       // `static_cast<uint16_t>(k.key)` -- la valeur NUMÉRIQUE
                       // de `Key`, pas le type. Épinglée en VALEUR ABSOLUE,
                       // jamais en relation (`PgDn == PgUp + 1` ne verrait pas
                       // une insertion AILLEURS dans l'énumération, qui décale
                       // les deux valeurs de concert sans changer leur écart) :
                       // si l'un de ces deux `static_assert` échoue à la
                       // compilation, une valeur a été insérée ou réordonnée
                       // dans `Key` (voir son commentaire dans
                       // input/events.hpp) et ce défilement répond désormais
                       // à la mauvaise touche -- silencieusement si on ne
                       // s'en assure pas ici.
                       static_assert(static_cast<uint16_t>(Key::PgUp) == 14,
                                     "Key::PgUp a change de valeur numerique : "
                                     "le defilement PgUp du moteur web "
                                     "repondrait a la mauvaise touche");
                       static_assert(static_cast<uint16_t>(Key::PgDn) == 15,
                                     "Key::PgDn a change de valeur numerique : "
                                     "le defilement PgDn du moteur web "
                                     "repondrait a la mauvaise touche");
                       if (m.key == static_cast<uint16_t>(Key::PgDn)) {
                         (void)scroll_by(st, static_cast<int32_t>(st.rows));
                       } else if (m.key == static_cast<uint16_t>(Key::PgUp)) {
                         (void)scroll_by(st, -static_cast<int32_t>(st.rows));
                       }
                       // dirty INCONDITIONNEL, même raison qu'avant la
                       // tâche 9 bis : Credit borne l'ÉMISSION, pas la
                       // composition, et un feed() qui ne composerait pas
                       // ici casserait web_renderer_sequence_numbers_never_repeat.
                       st.dirty = true;
                     },
                     [&](const MouseIn& m) {
                       TabState& st = tabs_[m.tab];
                       st.in_seq = m.in_seq;
                       bool bouge = false;
                       // MÊME GARDE-FOU QUE POUR Key::PgUp/PgDn CI-DESSUS
                       // (ruling T9bis-R3), même raison : `m.action` traverse
                       // `web::MouseIn::action` (un `uint8_t` NU) depuis
                       // `WebApp::on_mouse()`, qui sérialise
                       // `static_cast<uint8_t>(m.action)` -- la valeur
                       // NUMÉRIQUE de `MouseAction`, pas le type. Épinglée en
                       // VALEUR ABSOLUE pour la même raison qu'un `PgDn ==
                       // PgUp + 1` ne suffirait pas pour Key.
                       static_assert(static_cast<uint8_t>(MouseAction::WheelUp) == 3,
                                     "MouseAction::WheelUp a change de valeur "
                                     "numerique : le defilement molette du "
                                     "moteur web repondrait au mauvais geste");
                       static_assert(static_cast<uint8_t>(MouseAction::WheelDown) == 4,
                                     "MouseAction::WheelDown a change de valeur "
                                     "numerique : le defilement molette du "
                                     "moteur web repondrait au mauvais geste");
                       if (m.action == static_cast<uint8_t>(MouseAction::WheelDown)) {
                         bouge = scroll_by(st, kWheelScrollRows);
                       } else if (m.action == static_cast<uint8_t>(MouseAction::WheelUp)) {
                         bouge = scroll_by(st, -kWheelScrollRows);
                       }
                       if (bouge) st.dirty = true;

                       // LE CLIC SUR a[href] (tâche 11). MÊME GARDE-FOU QUE
                       // Key::PgUp/PgDn et WheelUp/WheelDown (ruling
                       // T9bis-R3) : `m.action` traverse le fil en uint8_t
                       // NU. Épinglée en VALEUR ABSOLUE : `Press == 0`
                       // aujourd'hui, et une insertion en tête de
                       // MouseAction ferait répondre ce clic au mauvais
                       // geste, silencieusement.
                       static_assert(static_cast<uint8_t>(MouseAction::Press) == 0,
                                     "MouseAction::Press a change de valeur numerique : "
                                     "le clic sur un lien du moteur web repondrait "
                                     "au mauvais geste");
                       if (m.action == static_cast<uint8_t>(MouseAction::Press) &&
                           m.button == 0 && st.page) {
                         const Page::LinkHit lien =
                             st.page->link_at(m.x, m.y, st.scroll);
                         if (lien.url) {
                           activate_link(st, loader_, *interrupt_, *lien.url);
                           st.dirty = true;
                         } else if (lien.has_href) {
                           // §13 : « href non analysable contre la base ->
                           // page "URL invalide : …", exactement comme la
                           // branche Navigate du J1 ». Un clic SILENCIEUX
                           // était le contraire de ce que le §13 demande, et
                           // de ce que l'autre motif de refus (lien trop
                           // long) fait déjà dans activate_link().
                           st.page = std::make_unique<PlainTextPage>(
                               "URL invalide : " + clamp_title(lien.href));
                           st.scroll = 0;
                           st.needs_layout = true;
                           st.dirty = true;
                         }
                       }
                     },
                     [&](const HistoryBack& m) {
                       // MÊME GARDE QUE LA BRANCHE Credit, ET POUR LA MÊME
                       // RAISON : tabs_[m.tab] CRÉERAIT l'onglet. Un
                       // message d'historique pour un onglet jamais ouvert
                       // ne doit rien ouvrir.
                       auto it = tabs_.find(m.tab);
                       if (it == tabs_.end()) return;
                       TabState& st = it->second;
                       // PILE VIDE : IGNORÉ (§13). Le bouton reste
                       // dessiné -- l'App n'a pas d'état grisé au J2.
                       if (st.back.empty()) return;
                       const Url dest = st.back.back();
                       st.back.pop_back();
                       if (st.current_url) st.forward.push_back(*st.current_url);
                       traverse_history(st, loader_, *interrupt_, dest);
                     },
                     [&](const HistoryForward& m) {
                       auto it = tabs_.find(m.tab);
                       if (it == tabs_.end()) return;
                       TabState& st = it->second;
                       if (st.forward.empty()) return;
                       const Url dest = st.forward.back();
                       st.forward.pop_back();
                       if (st.current_url) st.back.push_back(*st.current_url);
                       traverse_history(st, loader_, *interrupt_, dest);
                     },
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
                     [&](const Stop&) {
                       // LE CHANGEMENT D'UNE LIGNE ANNONCÉ AU §14.1 : c'est
                       // lui qui donne à Interrupt::request_stop() son
                       // premier appelant de production (tâche 9 bis).
                       interrupt_->request_stop();
                     },
                 },
                 msg);
      continue;
    }

    if (const std::optional<Response> resp = loader_.poll(*interrupt_)) {
      apply_response(tabs_, *resp);
      continue;
    }

    bool une_mise_en_page = false;
    for (auto& [tab, st] : tabs_) {
      (void)tab;
      if (st.needs_layout && st.page && st.cols != 0) {
        // AVANT CHAQUE layout(), PAS SEULEMENT ENTRE DEUX NAVIGATIONS :
        // un Stop peut avoir été armé par une mise en page précédente
        // (celle-là même qui a produit la page d'erreur "chargement
        // interrompu") sans qu'aucune navigation nouvelle ne soit
        // arrivée depuis -- un simple redimensionnement de viewport ne
        // doit pas hériter d'un arrêt qui ne le concernait pas.
        interrupt_->reset();
        const Halt h = st.page->layout(st.cols, *interrupt_);
        // APRÈS LA MISE EN PAGE, JAMAIS AVANT : height() vient de changer,
        // et un st.scroll hérité de l'ancienne hauteur peint un ÉCRAN
        // BLANC dès que le document RACCOURCIT (élargir la fenêtre replie
        // moins). Voir clamp_scroll() plus haut pour la mesure.
        clamp_scroll(st);
        if (h == Halt::Done && st.pending_fragment) {
          // APRÈS LA MISE EN PAGE, ET SEULEMENT SUR Done : sur Stopped la
          // liste d'affichage est PARTIELLE, la rangée trouvée serait
          // fausse, et needs_layout reste vrai -- le tour suivant
          // l'appliquera sur une liste complète.
          apply_fragment(st, *st.pending_fragment);
          // CONSOMMÉ : sans ce reset, chaque redimensionnement de fenêtre
          // ramènerait l'utilisateur à l'ancre, annulant tout défilement.
          st.pending_fragment.reset();
        }
        // IL N'Y A PAS DE ROND, IL Y A UNE REPRISE -- et le garde dit
        // lesquelles des trois causes d'arrêt sont reprenables (voir
        // arret_definitif(), renderer.hpp). `une_mise_en_page = true` DANS
        // LES DEUX CAS renvoie au sommet de for(;;), qui dépile d'abord le
        // `Stop` que pump() y a empilé, puis rejoue la passe après un
        // interrupt_->reset().
        //
        // ⚠️ ET CE QUE CETTE REPRISE COÛTE AU J2 : PlainTextPage::layout()
        // fait `rows_.clear()` à sa première ligne, donc la seconde
        // tentative RECOMMENCE, elle ne CONTINUE pas. Un démon félon qui
        // enverrait des `Stop` en rafale ferait donc piétiner le document
        // -- sans jamais figer le moteur, qui lit son socket à chaque tour.
        // ⚠️ AU FUTUR DANS UNE PROSE LIVRÉE : la reprise INCRÉMENTALE du
        // §10.2 EST LÀ depuis la tâche 7 -- `DisplayList::Block` porte
        // `built_at_revision`, `built_at_cols`, `built_at_first`,
        // `built_at_last`, et `HtmlPage::layout()` ne rebâtit que les blocs
        // périmés. Ce qui recommence, c'est `PlainTextPage` SEULE. La phrase
        // exacte est donc : `PlainTextPage` recommence ; `HtmlPage`, lui,
        // reprend. À ne pas confondre avec le rond que arret_definitif()
        // ferme, qui est d'une autre nature.
        st.needs_layout = (h != Halt::Done) && !arret_definitif();
        st.dirty = true;
        une_mise_en_page = true;
      }
    }
    if (une_mise_en_page) continue;

    break;  // inbox_ vide, aucune réponse en attente, aucune page à mettre en page
  }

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
      // LE VRAI TITRE (tâche 11), À LA PLACE DE LA CONSTANTE. Une page sans
      // <title> (PlainTextPage, ou un document HTML qui n'en porte pas)
      // rend une vue vide -- "Navigateur" reste alors le repli, jamais une
      // chaîne vide affichée dans la barre de titre du bureau.
      const std::string_view brut = st.page ? st.page->title() : std::string_view();
      const std::string titre = brut.empty() ? std::string("Navigateur") : clamp_title(brut);
      const Status maintenant{tab, st.in_seq, titre, st.url};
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
  journal.note("demarrage pid=" + std::to_string(static_cast<unsigned>(::getpid())));
  arm_crash_note(journal.path());

  RendererCore core;
  // LA POMPE D'INTERRUPTION, BRANCHÉE SUR LE MÊME DESCRIPTEUR (tâche 9 bis) :
  // pendant qu'une mise en page ou un chargement de fichier bloquent (le
  // moteur EN A LE DROIT, décision 3.3), c'est cette Source qui lit -- sans
  // bloquer -- le socketpair pour y trouver un éventuel Stop, une
  // navigation ailleurs, un redimensionnement ou une fermeture, qui doivent
  // TOUS aboutir. C'est LE changement d'une ligne annoncé au §14.1.
  Interrupt interrupt([&] { return core.pump(sock_fd); });
  core.set_interrupt(interrupt);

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
