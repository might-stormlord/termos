# Navigateur — Jalon 1 : la fenêtre et le tuyau — plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Le Navigateur existe dans le menu du bureau, il tourne dans **son propre
processus**, il affiche un fichier texte local replié à la largeur de sa fenêtre, et sa
mort ne coûte ni le bureau, ni un zombie, ni une boucle active.

**Architecture:** Une `App` **mince** dans le démon (`src/apps/browser/`) et un **moteur**
dans un processus enfant (`termos --web-renderer`, `src/web/`), reliés par un `socketpair`
et un **second protocole** (`src/web/wire/`) qui n'est pas `sshos::Msg`. L'`App` possède le
chrome — barre d'URL, ligne d'état, bande d'erreur — pour qu'il reste cliquable **quand le
moteur est mort** ; le fil ne transporte que la zone de contenu, sous forme de **grille
complète compressée par plages**, jamais de différentiel. Un **crédit d'une trame** cale la
cadence sur le plus lent des trois : le moteur, le `FrameClock` à 33 ms, et le débit réel du
lien SSH.

**Tech Stack:** C++20 (bibliothèque standard + POSIX/Linux uniquement), CMake ≥ 3.20 sans
une ligne de logique ajoutée, harnais de test maison (`tests/harness.hpp`), Python 3 pour
l'outillage hors ligne (`tools/`).

**Spec:** [`docs/superpowers/specs/2026-08-21-navigateur-design.md`](../specs/2026-08-21-navigateur-design.md) — **à lire en entier avant la première ligne de code.** Ce plan
argumente à partir d'elle et ne la répète pas ; les deux voyagent ensemble.

**Point de départ :** branche `m1-noyau`, arbre propre. ⚠️ **Les compteurs du dépôt périment
à chaque commit — les recompter, jamais les citer** (les quatre commandes sont en tête de
`docs/REPRISE.md`). Le critère de ce plan n'est jamais « N cas », c'est **« 0 en echec, 0
assertions echouees »**.

---

## Global Constraints

Ces règles valent pour **toutes** les tâches, sans être répétées dans chacune. Elles
viennent du §4 de `docs/REPRISE.md` et du §2 de la spec.

- **`CMakeLists.txt` ne gagne aucune logique.** Pas de cible `install()`, pas de
  `configure_file`, pas de `-D`. Les fichiers neufs sont pris par les globs
  `CONFIGURE_DEPENDS`. Le C++ ne doit jamais dépendre de ce que CMake sait.
- **Tout fichier de test est À PLAT dans `tests/`**, nommé `test_*.cpp`. `file(GLOB …
  tests/test_*.cpp)` **n'est pas récursif** : un `tests/web/test_x.cpp` serait ignoré **en
  silence**, la suite resterait verte, et le test n'existerait pas.
- **`file(GLOB_RECURSE … src/*.cpp)` EST récursif**, donc **tout `src/web/**/*.cpp` est lié
  dans le démon**. ⚠️ **Aucun constructeur global non trivial dans `src/web/`** : il
  s'exécuterait au démarrage du bureau. Tables en `inline constexpr` ou statiques locales de
  fonction. Vérifiable :
  `nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep web` doit être vide.
- **Le glob ne prend que `.cpp`.** Aucun `.c`, jamais.
- **`src/main.cpp` est HORS de `sshos_core`** : rien de ce qui s'y trouve n'est testable, et
  c'est là que **deux** défauts de redémarrage se sont déjà cachés. Le point d'entrée du
  moteur est donc une **fonction** de `sshos_core`, appelée par une ligne de `main.cpp`.
- **Zéro dépendance externe.** Ni gtest, ni ncurses, ni fmt, ni bibliothèque JSON.
- **Un thread, un `epoll`, aucun mutex** *dans le démon*. Le moteur, lui, a le droit de
  bloquer — c'est toute la raison d'être de la décision 3.3.
- **`render()` ne touche ni au disque ni au réseau.** Vaut pour l'`App` mince.
- ⚠️ **LES BLOCS DE CODE DE CE PLAN SONT ÉCRITS SANS ACCENTS DANS LEURS COMMENTAIRES.**
  C'est un artefact de rédaction, **pas une décision** — et la tâche 0 s'y est fait prendre :
  un commentaire accentué de `proto.cpp` a perdu ses accents en déménageant dans
  `framing.cpp`. **En transcrivant un bloc de code de ce plan, restaurer les accents.**
  « Verbatim » porte sur le code, jamais sur l'orthographe des commentaires.
- ⚠️ **LES NOMS DE FONCTION SONT EN ANGLAIS, Y COMPRIS LES AIDES LOCALES DES TESTS.**
  Mesuré sur le code antérieur à ce jalon : **aucune** fonction n'y porte de nom français.
  Les **variables locales**, elles, en portent (16 occurrences : `vu`, `taille`, `fin`,
  `vide`, `signaux`…), donc celles-là suivent l'usage établi et se laissent tranquilles.
  La première rédaction de ce plan introduisait neuf fonctions à nom français ; elles ont
  été renommées.
- **Commentaires en français ACCENTUÉ**, identifiants en **anglais** : `PascalCase` types,
  `snake_case` méthodes, `snake_case_` membres, `kPascalCase` constantes, `enum class`
  systématique, API de test suffixées **`_for_tests`** (c'est ce qui rend `balayage.py`
  exploitable).
- **`\033`, jamais `\e`.** Une occurrence casse la compilation du projet entier.
- **Les libellés vus par l'utilisateur sont SANS accents** (`Navigateur`, `Recharger`,
  `Arreter`) — comme `Ranger les fenetres` et `Fermer la session`.
- **Messages de commit en français sans accents.**
- **La souris d'abord.** Toute fonction du navigateur doit être atteignable **sans
  raccourci clavier**. Le motif maison est le menu au bouton droit avec les raccourcis
  affichés en face.
- **`[[nodiscard]]` sur tout ce qui vérifie ou parse.** ⚠️ Règle **neuve** dans ce projet :
  `[[nodiscard]]` n'existait nulle part dans `src/` avant ce jalon.
  🔴 **ET ELLE A AVEUGLÉ LE BALAYAGE DES ORPHELINES, mesuré le 22 août 2026.** Le motif
  `DECL` de `tools/balayage.py` exige que la ligne commence par une **lettre** : une
  déclaration `[[nodiscard]] bool ok() const` lui est donc **invisible**. Dix-sept
  déclarations de `src/` l'étaient déjà, et le nombre grandit à chaque tâche — autrement
  dit, la convention neuve de ce jalon **désactivait silencieusement la principale défense
  du projet contre son défaut signature**, celui qui revient vingt-quatre fois. Corrigé à la
  tâche 6, éprouvé contre une réponse connue. **Troisième fois que cet outil est pris en
  défaut** ; les deux premières sont au §9 bis de `REPRISE.md`.
  ⚠️⚠️ **LES BLOCS DE CODE DE CE PLAN L'ONT DÉJÀ OMIS DEUX FOIS** — `ByteReader::ok()`
  (tâche 0) et les deux `Decoder::next()` (tâche 1), rattrapés chaque fois par la revue.
  **En cas de désaccord entre un extrait de code de ce plan et cette règle, LA RÈGLE
  GAGNE.** Un extrait n'est pas une décision de conception : c'est de la prose que j'ai
  tapée, et elle se trompe.
- **Préfixe de test `TEST(web_<module>_…)`** pour tout ce qui vit sous `src/web/`, et
  `TEST(browser_…)` pour `src/apps/browser/` — pour qu'un `FILTERS = ["web_wire_"]` de
  campagne soit mécanique. C'est la parade directe à l'incident du filtre `["files_"]` qui
  ne voyait pas `copy_`.
- **Jamais de commande détachée** (`&`, `nohup`, `disown`) : deux agents s'y sont bloqués
  définitivement sur ce projet.
- **`/var/tmp`, jamais `/tmp`** pour les campagnes de mutation et les builds de côté :
  `/tmp` est un tmpfs de 2,7 Go qu'une compilation d'essai a déjà rempli.
- **Commandes de vérification :**
  - `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests`
  - filtre : `./build-release/termos_tests web_`
  - attendu : `0 en echec, 0 assertions echouees`, **zéro avertissement**
    (`-Wall -Wextra -Wpedantic -Werror`), en `Release` **et** en `Debug` (ASan + UBSan).

### Le rythme, invariant depuis le jalon 3

1. **Les tests d'abord, et le rouge est CONSTATÉ**, pas supposé. Un cas qui passe du premier
   coup ne prouve rien.
2. Le code minimal qui le fait passer.
3. **Campagne de mutation** (`tools/mutation.py`) sur ce que la tâche vient d'écrire.
4. **Chaque survivante devient un cas**, ou une équivalence **déclarée sur place** dans un
   commentaire qui dit pourquoi elle est inobservable.
5. Un commit par tâche.

⚠️ **Deux adaptations honnêtes** (§15.7 de la spec) : sur un module à vecteurs, le rouge des
cas **positifs** ne prouve rien — c'est le cas **négatif** qu'il faut voir échouer. Et un
test piloté par fichier qui ne charge rien **passe au vert avec zéro cas** : tout test à
vecteurs commence par `REQUIRE(cases.size() >= N)`, **N en dur**.

---

## ⚠️ Ce que ce jalon ne livre PAS — à dire maintenant, pas à la livraison

Le §3 de `REPRISE.md` porte la leçon en toutes lettres : à la livraison du jalon 1 du
projet, l'utilisateur a été déçu (« aucun changement sur l'app c'est encore que des click de
souris »), et la conclusion écrite est **« il faut le dire avant, pas après »**.

**À la fin de ce jalon, le Navigateur n'affiche AUCUNE page web.** Pas de HTML, pas de CSS,
pas de JavaScript, pas d'images, pas de réseau, pas de `https://`. Il affiche **du texte
brut** venu de `file:` et de `data:`, replié à la largeur.

Ce qu'il prouve, en revanche, est ce qui coûte le plus cher à rattraper après coup : que le
processus se lance, se parle, se récolte, meurt sans emporter le bureau, se cale sur le
débit du lien, et s'interrompt quand on le lui demande. **Tous les appelants existent et
tournent** — c'est la parade, à l'échelle du chantier, au défaut qui revient vingt-quatre
fois dans ce projet.

Hors périmètre explicite du J1, et ce n'est pas un oubli : `tools/atteignabilite.py`
(§15.2 de la spec) attend le premier satellite — tant que `src/web/` ne porte qu'un chemin,
`balayage.py` et `couches.py` suffisent, et un outil qu'on ne peut pas éprouver contre une
réponse connue dérive.

---

## Structure des fichiers

| Fichier | Responsabilité | Tâche |
|---|---|---|
| `src/common/wirebuf.hpp` *(créer)* | `ByteSink` / `ByteReader` — les primitives d'octets, déplacement pur depuis `proto.cpp` | 0 |
| `src/common/framing.{hpp,cpp}` *(créer)* | `FrameReader{FrameLimits}` — l'arithmétique d'enveloppe **seule** | 0 |
| `src/common/proto.cpp` *(modif)* | `Decoder` devient une enveloppe mince ; **la surface publique ne bouge pas d'un caractère** | 0 |
| `src/web/wire/wire.{hpp,cpp}` *(créer)* | Le second protocole : `ToEngine`, `FromEngine`, deux décodeurs qui **échouent** sur un tag inconnu | 1 |
| `tools/couches.py` *(créer)* | Le garde de la règle de couches : trois arêtes interdites, `--strict` | 1 |
| `src/apps/browser/spawn.{hpp,cpp}` *(créer)* | Le lancement **durci** du moteur : `fork()` simple, masque, oom +500, `setsid`, `setrlimit`, `no_new_privs`, tube d'errno | 2 |
| `src/web/renderer/renderer.{hpp,cpp}` *(créer)* | La boucle du processus enfant | 3 |
| `src/apps/browser/browser.{hpp,cpp}` *(créer)* | `WebApp` — le chrome, la grille reçue, le routage des entrées | 3 |
| `src/app/catalog.cpp` *(modif)* | L'entrée `{"navigateur", "Navigateur", &make_browser}` | 3 |
| `src/main.cpp` *(modif)* | La branche `--web-renderer`, **avant** le bloc `current_socket_name()` | 3 |
| `src/web/engine/interrupt.hpp` *(créer)* | `Interrupt` — la couture passée **par référence dans toute boucle longue** | 6 |
| `src/web/engine/page.{hpp,cpp}` *(créer)* | `Page` (contrat) et `PlainTextPage` (repli à la largeur, défilement) | 7 |
| `src/web/url/url.{hpp,cpp}` *(créer)* | Analyse, normalisation, résolution relative | 8 |
| `tools/vecteurs.py` *(créer)* | Conversion **hors ligne, une fois**, des suites amont vers `tests/vectors/` | 8 |
| `src/web/loader/loader.{hpp,cpp}` *(créer)* | `Loader` **asynchrone** dès le J1, implémenté en synchrone ; `file:` et `data:` | 9 |
| `src/apps/browser/urlbar.{hpp,cpp}` *(créer)* | La barre d'URL — `layout()` / `draw()` / `hit()` sur la **même** géométrie | 10 |
| `tools/verif_navigateur.py` *(créer)* | La sonde bout-en-bout : ouvrir par un **clic**, lire la **grille rejouée** | 12 |
| `tools/verif_moteur_meurt.py` *(créer)* | `kill -9` : la fenêtre survit, aucun zombie, le démon ne tourne pas à vide | 12 |
| `tools/verif_contrepression.py` *(créer)* | L'`OutQueue` du client ne déborde **jamais** | 12 |

**Tests créés** (tous à plat dans `tests/`) : `test_wirebuf.cpp`, `test_framing.cpp`,
`test_web_wire.cpp`, `test_web_wire_fuzz.cpp`, `test_browser_spawn.cpp`,
`test_browser.cpp`, `test_web_interrupt.cpp`, `test_web_page.cpp`, `test_web_url.cpp`,
`test_web_loader.cpp`, `test_browser_urlbar.cpp`.

---

## L'ordre, et pourquoi il n'est pas celui d'un navigateur

L'ordre naturel — transport, puis HTML, puis CSS, puis peinture — garantirait **des mois de
code sans appelant**, c'est-à-dire exactement le défaut qui a coûté à ce projet un `vim`
inutilisable, un bureau sans curseur, une molette qui n'atteignait rien et un collage qui ne
faisait rien. Donc on inverse : **la tranche verticale d'abord** (tâche 3), puis on remplit.

À la fin de la **tâche 3**, tout ce qui peut être oublié existe et tourne : l'entrée du
catalogue, le `fork`/`execve`, le socketpair, les deux `std::visit`, l'`OutQueue`, la
récolte. Chaque module ultérieur atterrit dans un chemin d'appel **qui tourne déjà**, et son
branchement est **le changement d'une ligne** — ce changement d'une ligne *est* la preuve de
l'appelant.

> **Ce plan compte 14 tâches là où le §14.2 de la spec en annonçait 11.** Trois différences,
> assumées et justifiées : le lancement durci du moteur est sorti de la tranche verticale
> (tâche 2) parce qu'un relecteur peut légitimement rejeter un `fork`/`execve` de sécurité
> tout en approuvant l'`App` qui s'en sert ; et la mort du moteur (tâche 5) est sortie de la
> tranche pour la même raison. Le §14.2 listait par ailleurs le catalogue en **neuvième**
> position, ce qui aurait laissé huit tâches sans appelant — c'est le §14.1 qui a raison
> contre le §14.2, et c'est lui qu'on suit.
>
> Et la **tâche 9 bis** a été ajoutée par le **balayage pré-vol** de ce plan : ni la spec ni
> la première rédaction ne branchaient `Page`, `parse_url` et `Loader` dans le moteur. C'est
> la vingt-cinquième occurrence du défaut signature, trouvée avant d'avoir coûté une ligne
> de code.

| # | Ce qu'elle livre | Sans processus ? |
|---|---|---|
| **0** | L'extraction préalable : `wirebuf` + `framing`. `Decoder` devient une enveloppe mince | ✅ unité seule |
| **1** | `web/wire` : le second protocole, ses plafonds recalculés, ses deux décodeurs stricts, `tools/couches.py` | ✅ unité seule |
| **2** | `spawn_engine()` : le lancement durci, éprouvé contre un faux binaire | fork réel |
| **3** | **LA TRANCHE VERTICALE.** Moteur bouchon qui peint une grille fixe, `WebApp`, catalogue, `main.cpp`. **Tout tourne.** | fork réel |
| **4** | Le crédit d'une trame — et la garantie qu'au repos le démon **ne se réveille pas** | ✅ unité seule |
| **5** | La mort du moteur : bande `[Recharger]`, budget stérile, récolte, **idempotence des deux signaux** | fork réel |
| **6** | `Interrupt` : la couture d'interruption, posée avant qu'il y ait quoi que ce soit à interrompre | ✅ unité seule |
| **7** | `Page` + `PlainTextPage` : repli à la largeur, défilement, `text_in_range` | ✅ unité seule |
| **8** | `web/url` + les ~700 cas WHATWG — le meilleur rapport valeur/effort du chantier | ✅ unité seule |
| **9** | `Loader` asynchrone (implémenté synchrone), `file:` et `data:` | ✅ unité seule |
| **9 bis** | **Le moteur charge, met en page et peint pour de vrai.** Ajoutée par le balayage pré-vol : rien ne branchait les tâches 7, 8 et 9 | ✅ unité seule |
| **10** | La barre d'URL, **souris d'abord** | ✅ unité seule |
| **11** | Le moteur bloqué : `in_seq`, son écho dans `Status`, bande `[Attendre] [Arreter]` | fork réel |
| **12** | La mesure de bande passante, les trois sondes, le balayage, la campagne du jalon | sondes |

---

# Tâche 0 — L'extraction préalable : `wirebuf` et `framing`

**Contexte.** `src/common/proto.cpp` contient, dans son espace anonyme, les primitives
d'octets **et** l'arithmétique d'enveloppe de `Decoder::next()`. Cette arithmétique-là a
déjà coûté **deux** correctifs : le calcul en 32 bits qui bouclait près de `0xFFFFFFFF`, et
la queue d'octets avalée par l'ancien `buf_.erase`. Le lien du moteur (tâche 1) a besoin
d'exactement la même, et le commentaire de `kHeaderSize` interdit lui-même la solution
paresseuse : *« deux copies entretenues à la main auraient pu diverger sans qu'aucun
avertissement du compilateur ne le signale »*.

**Ce que cette tâche NE fait PAS : changer un comportement.** La surface publique de
`sshos::Decoder` ne bouge pas d'un caractère, et `tests/test_proto.cpp` (17 cas) est le
filet. Aucun cas n'est modifié.

**Files:**
- Create: `src/common/wirebuf.hpp`
- Create: `src/common/framing.hpp`, `src/common/framing.cpp`
- Modify: `src/common/proto.hpp` (le membre `frames_` remplace `buf_`/`pos_`/`failed_`)
- Modify: `src/common/proto.cpp` (`Decoder` devient une enveloppe mince)
- Test: `tests/test_wirebuf.cpp` *(créer)*, `tests/test_framing.cpp` *(créer)*,
  `tests/test_proto.cpp` *(inchangé — c'est le filet)*

**Interfaces:**
- Consumes: rien de neuf.
- Produces:
  - `sshos::ByteSink{std::string& out}` — `u8(uint8_t)`, `u16(uint16_t)`, `u32(uint32_t)`,
    `str(std::string_view)`.
  - `sshos::ByteReader{std::string_view}` — `u8()`, `u16()`, `u32()`, `str()`,
    `[[nodiscard]] bool ok() const`, `[[nodiscard]] bool exhausted() const`.
    ⚠️ **Pas de `pos()`** : la première rédaction en portait une, et la revue de la tâche 0
    a montré qu'elle n'avait **aucun appelant** — ni en production, ni en test, ni dans un
    seul des treize briefs suivants. Une méthode née sans appelant ne doit pas naître ; le
    jour où un décalage d'octets servira, elle reviendra **avec** son appelant, et ce
    changement d'une ligne sera la preuve.
  - `sshos::FrameLimits{size_t max_body; size_t max_buffer; size_t release_capacity;}`
  - `sshos::kFrameHeaderSize` (= 5), `sshos::Frame{uint8_t tag; std::string_view body;}`
  - `sshos::FrameReader{FrameLimits}` — `void feed(std::string_view)`,
    `[[nodiscard]] std::optional<Frame> peek()`, `void consume()`,
    `[[nodiscard]] bool failed() const`, `void fail()`,
    `size_t buffer_capacity_for_tests() const`.

---

- [ ] **Step 1 : écrire `src/common/wirebuf.hpp`**

C'est un déplacement, pas une conception : le corps de chaque fonction vient de l'espace
anonyme de `proto.cpp`. Un seul commentaire est neuf, et il porte un piège réel.

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace sshos {

// LES PRIMITIVES D'OCTETS DU PROJET : gros-boutiste, longueurs sur 32 bits.
//
// Elles vivaient dans l'espace anonyme de proto.cpp. Elles en sortent parce
// que le lien demon <-> moteur web (src/web/wire/) a besoin EXACTEMENT des
// memes, et que deux copies entretenues a la main auraient pu diverger sans
// qu'aucun avertissement du compilateur ne le signale -- c'est mot pour mot
// l'argument que porte deja le commentaire de kHeaderSize (proto.hpp), et il
// vaut deux fois plus ici, ou le second lecteur est le processus le moins
// digne de confiance du systeme.
//
// EN-TETE SEUL, aucune unite de compilation : tout est trivial et appele
// serre dans les boucles d'encodage.

class ByteSink {
 public:
  explicit ByteSink(std::string& out) : out_(&out) {}

  void u8(uint8_t v) { *out_ += static_cast<char>(v); }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v >> 8));
    u8(static_cast<uint8_t>(v & 0xFF));
  }
  void u32(uint32_t v) {
    u16(static_cast<uint16_t>(v >> 16));
    u16(static_cast<uint16_t>(v & 0xFFFF));
  }

  // Longueur sur 32 bits, puis les octets bruts.
  void str(std::string_view s) {
    u32(static_cast<uint32_t>(s.size()));
    out_->append(s);
  }

 private:
  std::string* out_;
};

class ByteReader {
 public:
  explicit ByteReader(std::string_view s) : s_(s) {}

  uint8_t u8() {
    if (i_ + 1 > s_.size()) { ok_ = false; return 0; }
    return static_cast<uint8_t>(s_[i_++]);
  }

  // LE `hi` NOMME N'EST PAS UN STYLE, C'EST LA CORRECTION D'UN PIEGE.
  // Ecrire `(u8() << 8) | u8()` laisse l'ordre d'evaluation des deux appels
  // NON SEQUENCE : le compilateur a le droit de lire l'octet de poids faible
  // en premier, et le decodeur rendrait alors des entiers a octets inverses
  // sur une autre version de GCC sans qu'une seule ligne du projet n'ait
  // change. La forme d'origine (proto.cpp) prenait deja cette precaution ;
  // la deplacer ici sans la comprendre l'aurait perdue.
  uint16_t u16() {
    const uint16_t hi = u8();
    return static_cast<uint16_t>((hi << 8) | u8());
  }
  uint32_t u32() {
    const uint32_t hi = u16();
    return (hi << 16) | u16();
  }

  std::string str() {
    const uint32_t n = u32();
    if (!ok_ || i_ + n > s_.size()) { ok_ = false; return {}; }
    // ACCOLADES, PAS PARENTHESES, et ce n'est pas du style : le motif DECL de
    // tools/balayage.py (l. 69) exige une parenthese apres l'identifiant, donc
    // `std::string out(...)` se fait prendre pour une DECLARATION DE FONCTION
    // et ressort en faux positif a chaque passage du balayage. Les accolades
    // font disparaitre le probleme a sa source -- ce qui vaut infiniment mieux
    // que de poser une exemption dans un outil de verification que ce projet a
    // deja pris en defaut deux fois.
    std::string out{s_.substr(i_, n)};
    i_ += n;
    return out;
  }

  // [[nodiscard]] comme exhausted() juste en dessous et failed() sur la classe
  // soeur : le §15.1 de la spec pose la regle sur tout ce qui VERIFIE ou parse,
  // et un resultat de verification ignore devient une erreur de compilation.
  [[nodiscard]] bool ok() const { return ok_; }

  // TOUT a ete lu, et rien n'a echoue. C'est le predicat exact que proto.cpp
  // ecrivait `!r.ok || r.i != len` : un corps qui laisse des octets non
  // consommes dans l'enveloppe qu'il a lui-meme declaree est un pair qui
  // viole le protocole qu'il pretend parler -- la « queue » silencieusement
  // avalee par l'ancien `buf_.erase`.
  [[nodiscard]] bool exhausted() const { return ok_ && i_ == s_.size(); }

 private:
  std::string_view s_;
  size_t i_ = 0;
  bool ok_ = true;
};

}  // namespace sshos
```

- [ ] **Step 2 : écrire les tests de `wirebuf`, et les voir échouer**

Créer `tests/test_wirebuf.cpp` :

```cpp
#include "common/wirebuf.hpp"

#include <string>

#include "harness.hpp"

using namespace sshos;

TEST(wirebuf_writes_big_endian_and_reads_it_back) {
  std::string out;
  ByteSink w(out);
  w.u8(0x7F);
  w.u16(0x1234);
  w.u32(0xDEADBEEF);
  w.str("bonjour");

  // GROS-BOUTISTE, et le test le pine octet par octet : un jour quelqu'un
  // « optimisera » ces fonctions avec un memcpy, et sur x86 le petit-boutisme
  // passerait tous les tests d'aller-retour sans en casser un seul.
  REQUIRE_EQ(out.size(), static_cast<size_t>(1 + 2 + 4 + 4 + 7));
  CHECK_EQ(static_cast<unsigned char>(out[1]), 0x12u);
  CHECK_EQ(static_cast<unsigned char>(out[2]), 0x34u);
  CHECK_EQ(static_cast<unsigned char>(out[3]), 0xDEu);
  CHECK_EQ(static_cast<unsigned char>(out[6]), 0xEFu);

  ByteReader r(out);
  CHECK_EQ(static_cast<unsigned>(r.u8()), 0x7Fu);
  CHECK_EQ(static_cast<unsigned>(r.u16()), 0x1234u);
  CHECK_EQ(r.u32(), 0xDEADBEEFu);
  CHECK_EQ(r.str(), std::string("bonjour"));
  CHECK(r.exhausted());
}

TEST(wirebuf_reader_fails_instead_of_reading_past_the_end) {
  const std::string court = "\x01\x02";
  ByteReader r(court);
  (void)r.u32();
  CHECK(!r.ok());
  CHECK(!r.exhausted());
}

TEST(wirebuf_reader_fails_on_a_string_longer_than_what_remains) {
  // Longueur annoncee : 1000. Octets disponibles : 3.
  std::string wire;
  ByteSink w(wire);
  w.u32(1000);
  wire += "abc";

  ByteReader r(wire);
  CHECK_EQ(r.str(), std::string());
  CHECK(!r.ok());
}

TEST(wirebuf_exhausted_is_false_when_bytes_remain) {
  std::string wire;
  ByteSink w(wire);
  w.u8(1);
  w.u8(2);

  ByteReader r(wire);
  (void)r.u8();
  CHECK(r.ok());
  CHECK(!r.exhausted());  // un octet de queue -- c'est ce que proto.cpp refuse
  (void)r.u8();
  CHECK(r.exhausted());
}
```

Run: `cmake --build build-release -j"$(nproc)" 2>&1 | tail -20`
Expected: **échec de compilation**, `fatal error: common/wirebuf.hpp: No such file or
directory` — si le fichier de l'étape 1 n'a pas encore été écrit. Si l'étape 1 est déjà
faite, ces quatre cas passent immédiatement : c'est du **déplacement**, et le §15.7 le dit —
sur du code déplacé, le rouge des cas positifs ne prouve rien. **Le rouge qui compte est à
l'étape 6.**

- [ ] **Step 3 : écrire `src/common/framing.hpp`**

```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sshos {

// L'ENVELOPPE, ET RIEN D'ELLE. 1 octet de tag, 4 octets de longueur, puis le
// corps. Extraite de Decoder::next() (proto.cpp) parce que cette
// arithmetique-la a deja coute DEUX correctifs -- le calcul en 32 bits qui
// bouclait pres de 0xFFFFFFFF, et la queue d'octets avalee par l'ancien
// `buf_.erase` -- et qu'elle allait etre reecrite une seconde fois pour le
// lien du moteur web.
//
// CE QU'ELLE NE DECIDE PAS, ET C'EST DELIBERE : ce qu'on fait d'un tag
// INCONNU. sshos::Decoder le SAUTE, parce que la compatibilite ascendante
// entre un client et un demon d'ages differents est voulue. web::ToEngine-
// Decoder ECHOUE, parce qu'un tag inconnu y veut dire « ce processus n'est
// pas celui que j'ai lance ». Les deux politiques sont justes, elles sont
// OPPOSEES, et c'est a l'appelant de la porter -- pas ici. Un relecteur qui
// voudrait « harmoniser » les deux doit lire le §6.1 de la spec navigateur
// d'abord.

struct FrameLimits {
  // Plafond du corps d'UN message : le champ longueur de l'enveloppe.
  size_t max_body = 0;
  // Plafond de l'extent NON CONSOMME du tampon de reassemblage
  // (buf_.size() - pos_ : les octets deja consommes en tete ne comptent pas).
  size_t max_buffer = 0;
  // Capacite au-dela de laquelle un tampon entierement vide rend sa memoire
  // au lieu de la garder en reserve.
  size_t release_capacity = 0;
};

// 1 octet de tag + 4 octets de longueur.
inline constexpr size_t kFrameHeaderSize = 5;

struct Frame {
  uint8_t tag = 0;
  // POINTE DANS LE TAMPON INTERNE : valide jusqu'au prochain consume(),
  // feed() ou fail(). C'est ce qui evite une copie du corps par message.
  std::string_view body;
};

class FrameReader {
 public:
  explicit FrameReader(FrameLimits limits) : limits_(limits) {}

  void feed(std::string_view bytes);

  // La prochaine enveloppe complete, SANS la consommer. nullopt si le tampon
  // n'en contient pas encore une entiere, ou si le lecteur est en echec.
  [[nodiscard]] std::optional<Frame> peek();

  // Consomme l'enveloppe rendue par le dernier peek(), et INVALIDE le `body`
  // qu'il avait rendu. Sans peek() prealable, ne fait rien.
  void consume();

  [[nodiscard]] bool failed() const { return failed_; }

  // Le pair a viole le protocole. Definitif : peek() ne rendra plus rien et
  // feed() n'agrandira plus le tampon. C'est a l'appelant de fermer la
  // connexion -- le lecteur n'a pas d'autre moyen de le signaler.
  void fail();

  // Diagnostic reserve aux tests : capacite physique du tampon interne.
  size_t buffer_capacity_for_tests() const { return buf_.capacity(); }

 private:
  void compact();

  FrameLimits limits_;
  std::string buf_;
  size_t pos_ = 0;      // octets deja consommes en tete de buf_
  size_t pending_ = 0;  // taille totale de l'enveloppe rendue par peek()
  bool failed_ = false;
};

}  // namespace sshos
```

- [ ] **Step 4 : écrire `src/common/framing.cpp`**

Chaque corps vient de `proto.cpp` ; les commentaires qui portent une mesure sont conservés
**mot pour mot**, parce que ce sont eux qui empêchent de « simplifier » un seuil.

```cpp
#include "common/framing.hpp"

#include "common/wirebuf.hpp"

namespace sshos {

void FrameReader::fail() {
  // Le pair a viole le protocole : plus rien de ce qu'il enverra n'est digne
  // de confiance. On efface le tampon (rien a en tirer) plutot que de le
  // laisser grossir en pure perte jusqu'a la fermeture par l'appelant.
  failed_ = true;
  pos_ = 0;
  pending_ = 0;
  buf_.clear();
  buf_.shrink_to_fit();
}

void FrameReader::compact() {
  if (pos_ == 0) return;

  // Cas du tampon totalement vide (pos_ == buf_.size() : plus un seul octet
  // non consomme, rien a preserver). shrink_to_fit() n'est qu'une requete non
  // contraignante cote norme ; l'echange avec une chaine temporaire vide,
  // lui, est l'idiome garanti pour rendre l'allocation. On ne le fait que si
  // la capacite a reellement explose : sur le chemin ordinaire -- vidage
  // complet a chaque lecture -- ce garde-fou ne se declenche jamais, donc pas
  // de cycle libere/realloue sur du trafic normal.
  if (pos_ == buf_.size() && buf_.capacity() >= limits_.release_capacity) {
    std::string{}.swap(buf_);
    pos_ = 0;
    return;
  }

  // On ne decale que lorsqu'au moins la moitie du tampon est du gaspillage
  // deja consomme. Le cout du decalage est alors borne par ce qui vient
  // d'etre consomme : le cout amorti sur tout un drain est LINEAIRE, quel que
  // soit son decoupage en feed(). Un seuil fixe ne suffirait pas -- pres du
  // plafond du tampon il redonnerait le comportement quadratique de
  // l'origine, mesure a 3,4 s pour 128 000 messages. En dessous de quelques
  // kilooctets, decaler le reste coute plus que l'interet de le faire.
  constexpr size_t kCompactMinSize = 4096;
  if (buf_.size() < kCompactMinSize || pos_ * 2 < buf_.size()) return;
  buf_.erase(0, pos_);
  pos_ = 0;
}

void FrameReader::feed(std::string_view bytes) {
  if (failed_) return;  // pair deja felon : ignorer, ne pas agrandir le tampon
  if (bytes.empty()) return;
  if (buf_.size() - pos_ + bytes.size() > limits_.max_buffer) {
    fail();
    return;
  }
  buf_.append(bytes);
}

std::optional<Frame> FrameReader::peek() {
  pending_ = 0;
  if (failed_) return std::nullopt;
  if (buf_.size() - pos_ < kFrameHeaderSize) return std::nullopt;

  ByteReader head(std::string_view(buf_).substr(pos_));
  const uint8_t tag = head.u8();
  const uint32_t len = head.u32();

  // TOUTE L'ARITHMETIQUE QUI SUIT SE FAIT EN size_t. `len` est un uint32_t,
  // jamais melange a un litteral `int` avant d'avoir ete elargi : lui
  // additionner un `5` litteral calculerait en 32 bits et BOUCLERAIT pour une
  // longueur proche de 0xFFFFFFFF. Ce bogue-la a deja ete corrige une fois,
  // pour cette raison precise.
  const size_t declared = kFrameHeaderSize + static_cast<size_t>(len);

  // Un pair qui annonce un message plus gros que ce que le pire cas legitime
  // exige ment ou attaque : on ne prend meme pas la peine d'accumuler les
  // octets pour le decouvrir plus tard, on coupe tout de suite -- sans
  // attendre que le tampon entier atteigne son propre plafond.
  if (len > limits_.max_body) {
    fail();
    return std::nullopt;
  }

  if (buf_.size() - pos_ < declared) return std::nullopt;  // pas encore tout arrive

  pending_ = declared;
  return Frame{tag, std::string_view(buf_).substr(pos_ + kFrameHeaderSize, len)};
}

void FrameReader::consume() {
  if (pending_ == 0) return;
  pos_ += pending_;
  pending_ = 0;
  compact();
}

}  // namespace sshos
```

- [ ] **Step 5 : écrire les tests de `framing`**

Créer `tests/test_framing.cpp` :

```cpp
#include "common/framing.hpp"

#include <string>

#include "harness.hpp"
#include "common/wirebuf.hpp"

using namespace sshos;

namespace {

// Des plafonds MINUSCULES, choisis pour que les cas de bord soient
// atteignables sans allouer 32 Mio par cas : c'est tout l'interet d'avoir
// sorti les limites dans une structure.
FrameLimits petits() { return FrameLimits{64, 256, 128}; }

std::string frame(uint8_t tag, std::string_view body) {
  std::string out;
  ByteSink w(out);
  w.u8(tag);
  w.u32(static_cast<uint32_t>(body.size()));
  out.append(body);
  return out;
}

}  // namespace

TEST(framing_yields_nothing_until_the_whole_envelope_has_arrived) {
  FrameReader f(petits());
  const std::string wire = frame(7, "bonjour");
  for (size_t i = 0; i + 1 < wire.size(); ++i) {
    f.feed(std::string_view(wire).substr(i, 1));
    CHECK(!f.peek().has_value());
  }
  f.feed(std::string_view(wire).substr(wire.size() - 1, 1));
  const auto got = f.peek();
  REQUIRE(got.has_value());
  CHECK_EQ(static_cast<unsigned>(got->tag), 7u);
  CHECK_EQ(std::string(got->body), std::string("bonjour"));
}

TEST(framing_peek_is_idempotent_until_consume) {
  FrameReader f(petits());
  f.feed(frame(3, "ab"));
  const auto a = f.peek();
  REQUIRE(a.has_value());
  const auto b = f.peek();
  REQUIRE(b.has_value());
  CHECK_EQ(std::string(b->body), std::string("ab"));
  f.consume();
  CHECK(!f.peek().has_value());
}

TEST(framing_fails_on_a_body_over_the_ceiling_without_buffering_it) {
  FrameReader f(petits());
  // Annonce 65 octets pour un plafond de 64, et n'en envoie AUCUN : le refus
  // doit tomber sur l'annonce, pas sur l'arrivee.
  std::string entete;
  ByteSink w(entete);
  w.u8(1);
  w.u32(65);
  f.feed(entete);
  CHECK(!f.peek().has_value());
  CHECK(f.failed());
}

TEST(framing_accepts_a_body_exactly_at_the_ceiling) {
  FrameReader f(petits());
  f.feed(frame(1, std::string(64, 'x')));
  const auto got = f.peek();
  REQUIRE(got.has_value());
  CHECK_EQ(got->body.size(), static_cast<size_t>(64));
  CHECK(!f.failed());
}

TEST(framing_fails_when_the_unconsumed_extent_passes_the_buffer_ceiling) {
  FrameReader f(petits());
  // 256 est le plafond ; on pousse 257 octets sans jamais rien consommer.
  f.feed(std::string(200, 'a'));
  CHECK(!f.failed());
  f.feed(std::string(57, 'b'));
  CHECK(f.failed());
}

TEST(framing_ignores_feed_once_failed) {
  FrameReader f(petits());
  f.fail();
  f.feed(frame(1, "x"));
  CHECK(!f.peek().has_value());
  CHECK(f.failed());
  CHECK(f.buffer_capacity_for_tests() < 64u);
}

TEST(framing_consume_without_peek_does_nothing) {
  FrameReader f(petits());
  f.feed(frame(2, "zz"));
  f.consume();  // aucun peek() prealable
  const auto got = f.peek();
  REQUIRE(got.has_value());
  CHECK_EQ(std::string(got->body), std::string("zz"));
}

TEST(framing_drains_many_small_frames_exactly) {
  // LE CAS QUI MORD LA COMPACTION. Assez de trames pour que buf_.size()
  // depasse kCompactMinSize (4096) et que pos_ franchisse la moitie : c'est
  // la branche `buf_.erase(0, pos_)`. Sans le `pos_ = 0` qui la suit, le
  // compte tombe.
  FrameReader f(FrameLimits{64, 1024 * 1024, 1024 * 1024});
  std::string wire;
  constexpr int kCount = 2000;
  for (int i = 0; i < kCount; ++i) wire += frame(1, "abcd");
  f.feed(wire);

  int lues = 0;
  while (f.peek().has_value()) {
    ++lues;
    f.consume();
  }
  CHECK_EQ(lues, kCount);
  CHECK(!f.failed());
}
```

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests framing_`
Expected: **PASS**, 8 cas. (Encore du déplacement : le rouge probant est à l'étape 6.)

- [ ] **Step 6 : LE ROUGE QUI COMPTE — casser `compact()` avant de brancher `Decoder`**

C'est ce que le §6.2 de la spec prescrit, et c'est la seule façon de prouver que le filet
`test_proto.cpp` **atteint réellement** le code extrait plutôt qu'une copie oubliée.

Dans `src/common/framing.cpp`, retirer temporairement le `pos_ = 0;` qui suit
`buf_.erase(0, pos_);` :

```cpp
  buf_.erase(0, pos_);
  // pos_ = 0;   <-- RETIRE VOLONTAIREMENT, LE TEMPS DE CONSTATER LE ROUGE
```

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests framing_`
Expected: **FAIL** —
`FAIL tests/test_framing.cpp:… CHECK_EQ(lues, kCount)` (`lues` retombe bien en dessous de
2000 : après l'`erase`, `pos_` désigne un endroit au-delà de ce qui reste, `buf_.size() -
pos_` s'annule, et `peek()` s'arrête).

**Remettre `pos_ = 0;` immédiatement**, et vérifier le retour au vert avant de continuer.

- [ ] **Step 7 : brancher `Decoder` sur `FrameReader`**

Dans `src/common/proto.hpp` : ajouter `#include "common/framing.hpp"`, puis remplacer le
corps privé de la classe et les deux accesseurs. **Aucune signature publique ne change** —
le membre est initialisé par NSDMI précisément pour que `Decoder d;` continue de compiler
sans qu'un constructeur déclaré n'apparaisse dans la surface :

```cpp
class Decoder {
 public:
  void feed(std::string_view bytes);
  std::optional<Msg> next();

  // (le commentaire existant de failed() est conserve tel quel)
  bool failed() const { return frames_.failed(); }

  // (le commentaire existant de buffer_capacity_for_tests() est conserve)
  size_t buffer_capacity_for_tests() const {
    return frames_.buffer_capacity_for_tests();
  }

 private:
  // LES TROIS PLAFONDS DU LIEN CLIENT <-> DEMON, et eux seuls. Le lien du
  // moteur web en a d'autres, quatre fois plus serres, parce que son pair est
  // moins digne de confiance (§6.3 de la spec navigateur) : c'est exactement
  // ce que cette structure rend possible sans dupliquer une ligne de
  // FrameReader.
  //
  // kReleaseCapacityThreshold valait deja kMaxBufferBytes ; le commentaire
  // qui explique POURQUOI cette valeur-la est reste dans proto.cpp, en face
  // de la definition.
  FrameReader frames_{FrameLimits{kMaxMessageBytes, kMaxBufferBytes, kMaxBufferBytes}};
};
```

Dans `src/common/proto.cpp` : `put_u8`/`put_u16`/`put_u32`/`put_str` et `struct Reader`
disparaissent de l'espace anonyme au profit de `ByteSink`/`ByteReader` ; `Decoder::fail()`
et `Decoder::compact()` disparaissent ; `next()` devient :

```cpp
std::optional<Msg> Decoder::next() {
  for (;;) {
    const std::optional<Frame> f = frames_.peek();
    if (!f) return std::nullopt;

    ByteReader r(f->body);
    std::optional<Msg> out;
    bool known_tag = true;

    switch (static_cast<Tag>(f->tag)) {
      case Tag::Hello: {
        Hello h;
        h.build_id = r.u32();
        h.cols = r.u16();
        h.rows = r.u16();
        h.term = r.str();
        h.colorterm = r.str();
        h.utf8 = r.u8() != 0;
        const uint32_t n = r.u32();
        for (uint32_t k = 0; k < n && r.ok(); ++k) {
          std::string key = r.str();
          h.env.emplace_back(std::move(key), r.str());
        }
        out = Msg{std::move(h)};
        break;
      }
      case Tag::Welcome: out = Msg{Welcome{}}; break;
      case Tag::Incompatible: out = Msg{Incompatible{r.str()}}; break;
      case Tag::Detached: out = Msg{Detached{r.str()}}; break;
      case Tag::Input: out = Msg{Input{r.str()}}; break;
      case Tag::Resize: { Resize z; z.cols = r.u16(); z.rows = r.u16(); out = Msg{z}; break; }
      case Tag::Frame: out = Msg{FrameMsg{r.str()}}; break;
      default:
        // (le long commentaire existant sur le tag inconnu est conserve MOT
        // POUR MOT : c'est lui qui dit pourquoi ce saut ne rouvre pas la
        // compatibilite de version, et pourquoi web/wire fait l'inverse.)
        known_tag = false;
        break;
    }

    if (!known_tag) {
      frames_.consume();
      continue;  // ne pas s'arreter sur un message deliberement ignore
    }

    // Un tag connu dont le corps ment sur ses propres longueurs internes, ou
    // qui laisse des octets non consommes dans l'enveloppe qu'il a lui-meme
    // declaree, est un pair qui viole le protocole qu'il pretend parler. Ce
    // n'est pas un trou de compatibilite : on ne devine pas ce qu'il voulait
    // dire, on ferme.
    if (!r.exhausted()) {
      frames_.fail();
      return std::nullopt;
    }

    frames_.consume();
    return out;
  }
}
```

⚠️ **`body_of()` garde sa forme en chaîne de `get_if`** dans cette tâche : la convertir en
`std::visit` exhaustif est un changement de comportement potentiel sur un chemin
d'**encodage** que `test_proto.cpp` couvre par aller-retour, et ce n'est pas ce que cette
tâche prétend faire. Le `std::visit` exhaustif est **obligatoire** côté `web/wire`
(tâche 1), où il est neuf.

- [ ] **Step 8 : constater le vert sur le filet, en Release ET en Debug**

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests`
Expected: `0 en echec, 0 assertions echouees`, **zéro avertissement**.

Run: `cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests`
Expected: idem, sous ASan + UBSan. ⚠️ C'est cette passe-là qui attraperait un
`string_view` pendouillant si `consume()` avait été appelé avant que le corps ne soit lu.

- [ ] **Step 9 : vérifier que rien n'a été laissé derrière**

```bash
grep -n 'put_u8\|put_u16\|put_u32\|put_str\|struct Reader' src/common/proto.cpp   # doit etre vide
python3 tools/balayage.py --strict                                                # aucun candidat neuf
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep -i 'framing\|wirebuf'  # doit etre vide
```

- [ ] **Step 10 : campagne de mutation**

```bash
cp tools/mutation.py /var/tmp/camp_t0.py
# FILES = ["src/common/framing.cpp"]  (wirebuf.hpp est en-tete seul : le muter
# recompile tout le projet, et ses quatre cas le couvrent deja)
# FILTERS = ["framing_", "wirebuf_", "proto_"]
DRY=1 python3 /var/tmp/camp_t0.py
python3 -u /var/tmp/camp_t0.py > /var/tmp/camp_t0.log
```

Chaque survivante devient un cas, ou une équivalence **déclarée sur place**. ⚠️ Une mutation
qui retire le seul usage d'un paramètre ne compile pas sous `-Werror` : c'est une mutation
**invalide**, pas une survivante.

- [ ] **Step 11 : commit**

```bash
git add src/common/wirebuf.hpp src/common/framing.hpp src/common/framing.cpp \
        src/common/proto.hpp src/common/proto.cpp \
        tests/test_wirebuf.cpp tests/test_framing.cpp
git commit -m "refactor(proto): extraire wirebuf et framing, Decoder devient une enveloppe mince"
```

---

# Tâche 1 — `web/wire` : le second protocole, et le garde de couches

**Contexte.** Le §6.1 de la spec donne quatre raisons vérifiables de **ne rien ajouter à
`sshos::Msg`** — le versionnement porterait à faux (`kBuildId` est l'axe client ↔ démon,
alors que le moteur est **toujours le même binaire** que le démon qui le lance), le plafond
de 32 Mio est dimensionné sur un autre pire cas, le modèle de menace est **inversé**, et une
divergence de règle est **voulue** : `proto.cpp` saute un tag inconnu, `web::` échoue dessus.

⚠️ **Cette inversion doit porter son commentaire en face**, sinon un relecteur
« corrigera » vers `proto.cpp` en croyant réparer une incohérence.

**Files:**
- Create: `src/common/overloaded.hpp`
- Modify: `src/daemon/session.cpp` (retire sa copie locale d'`overloaded`, inclut l'en-tête)
- Create: `src/web/wire/wire.hpp`, `src/web/wire/wire.cpp`
- Create: `tools/couches.py`
- Test: `tests/test_web_wire.cpp`, `tests/test_web_wire_fuzz.cpp`

**Interfaces:**
- Consumes: `sshos::ByteSink`, `sshos::ByteReader`, `sshos::FrameReader`, `sshos::FrameLimits`
  (tâche 0) ; `sshos::Color`, `sshos::ColorKind`, `sshos::attr::*` (`render/cell.hpp`).
- Produces (tout dans `namespace sshos::web`) :
  - `using TabId = uint32_t;`
  - constantes : `kWireVersion`, `kMaxViewportCols`, `kMaxViewportRows`,
    `kMaxMessageBytes`, `kMaxBufferBytes`, `kMaxUrlBytes`, `kMaxTitleBytes`, `kAttrMask`
  - démon → moteur : `Open{tab}`, `Close{tab}`, `Navigate{tab,url}`,
    `Viewport{tab,cols,rows}`, `KeyIn{tab,in_seq,key,ch,mods}`,
    `MouseIn{tab,in_seq,action,button,x,y,mods}`, `Credit{tab,seq}`, `Stop{tab}` ;
    `using ToEngine = std::variant<…>`
  - moteur → démon : `WireRun{ch,fg,bg,attrs,count}`, `WireRow{y,runs}`,
    `Grid{tab,seq,cols,rows,rows_data}`, `Status{tab,in_seq,title,url}` ;
    `using FromEngine = std::variant<Grid, Status>`
  - `std::string encode(const ToEngine&)`, `std::string encode(const FromEngine&)`
  - `class ToEngineDecoder` et `class FromEngineDecoder`, chacune :
    `void feed(std::string_view)`, `[[nodiscard]] std::optional<T> next()`,
    `[[nodiscard]] bool failed() const`

---

- [ ] **Step 1 : sortir `overloaded` de `session.cpp` vers un en-tête partagé**

Le §15.1 de la spec l'écrit noir sur blanc : *« l'idiome est déjà en tête de
`src/daemon/session.cpp` — l'utiliser, pas le recopier »*. Le J1 en a besoin **deux fois**
(un `std::visit` dans chaque sens), le J3 en aura besoin davantage, et une quatrième copie
est exactement le genre de duplication silencieuse que ce projet punit (défaut n° 9).

Créer `src/common/overloaded.hpp` :

```cpp
#pragma once

namespace sshos {

// LE GARDE PERMANENT DU PROJET, en six lignes.
//
// Combine plusieurs lambdas en un objet appelable unique, a donner a
// std::visit. Sans `default` ni surcharge generique `auto&&`, l'ensemble doit
// couvrir CHAQUE alternative du variant, sans quoi la resolution echoue -- a
// la COMPILATION, sur toutes les machines, en nommant le type oublie.
//
// C'est ce qui ferme la famille de defaut la plus couteuse de ce projet : du
// code branche nulle part (§9 bis de docs/REPRISE.md, vingt-quatre fois).
// Session::on_input a ete le premier appelant ; le lien du moteur web est le
// deuxieme et le troisieme.
//
// NE JAMAIS ajouter de `default`, de `auto&&` fourre-tout ni de surcharge
// generique dans un visit qui s'en sert : chacun de ces trois gestes rend le
// silence a la porte d'entree.
template <class... Ts>
struct overloaded : Ts... {
  using Ts::operator()...;
};
template <class... Ts>
overloaded(Ts...) -> overloaded<Ts...>;

}  // namespace sshos
```

Dans `src/daemon/session.cpp` : retirer les six lignes du template (l. 32-37) et le
commentaire qui les précède **en le déplaçant dans le nouvel en-tête** (il ne doit pas
disparaître), puis ajouter `#include "common/overloaded.hpp"`. Le `std::visit` de
`Session::on_input` ne change pas d'un caractère.

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests session_`
Expected: **PASS** — c'est un déplacement, la suite du démon est le filet.

- [ ] **Step 2 : écrire les tests du protocole, et voir le rouge**

Créer `tests/test_web_wire.cpp`. **Les cas qui comptent sont les négatifs** (§15.7) : un
aller-retour sur une fonction vide échoue d'avance et ne prouve rien ; ce qu'il faut
constater rouge, c'est un décodeur qui **accepte** un message malformé.

```cpp
#include "web/wire/wire.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "common/wirebuf.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

Grid petite_grille() {
  Grid g;
  g.tab = 3;
  g.seq = 42;
  g.cols = 4;
  g.rows = 2;
  WireRow r0;
  r0.y = 0;
  r0.runs.push_back(WireRun{U'a', Color::rgb(1, 2, 3), Color::indexed(9), attr::Bold, 4});
  WireRow r1;
  r1.y = 1;
  r1.runs.push_back(WireRun{U' ', Color::def(), Color::def(), 0, 4});
  g.rows_data.push_back(r0);
  g.rows_data.push_back(r1);
  return g;
}

// Bat une enveloppe a la main : c'est le seul moyen de fabriquer un corps
// malforme, l'encodeur ne sachant produire que du legal.
std::string enveloppe(uint8_t tag, std::string_view corps) {
  std::string out;
  ByteSink w(out);
  w.u8(tag);
  w.u32(static_cast<uint32_t>(corps.size()));
  out.append(corps);
  return out;
}

}  // namespace

TEST(web_wire_roundtrips_every_message_to_the_engine) {
  const std::vector<ToEngine> tous = {
      ToEngine{Open{7}},
      ToEngine{Close{7}},
      ToEngine{Navigate{7, "file:///etc/os-release"}},
      ToEngine{Viewport{7, 100, 36}},
      ToEngine{KeyIn{7, 11, 3, U'z', 4}},
      ToEngine{MouseIn{7, 12, 1, 2, 40, 12, 0}},
      ToEngine{Credit{7, 42}},
      ToEngine{Stop{7}},
  };
  // SI CE CHIFFRE NE CORRESPOND PLUS, c'est qu'une alternative a ete ajoutee
  // au variant sans etre ajoutee ici : le std::visit de encode() ne compilera
  // pas, mais l'aller-retour, lui, se tairait.
  REQUIRE_EQ(tous.size(), std::variant_size_v<ToEngine>);

  ToEngineDecoder d;
  std::string fil;
  for (const ToEngine& m : tous) fil += encode(m);
  d.feed(fil);

  size_t lus = 0;
  while (const auto got = d.next()) {
    REQUIRE(got->index() == tous[lus].index());
    ++lus;
  }
  CHECK_EQ(lus, tous.size());
  CHECK(!d.failed());
}

TEST(web_wire_roundtrips_a_grid_cell_for_cell) {
  const Grid g = petite_grille();
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  const auto got = d.next();
  REQUIRE(got.has_value());
  const Grid* back = std::get_if<Grid>(&*got);
  REQUIRE(back != nullptr);
  CHECK_EQ(back->tab, g.tab);
  CHECK_EQ(back->seq, g.seq);
  CHECK_EQ(back->cols, g.cols);
  CHECK_EQ(back->rows, g.rows);
  REQUIRE_EQ(back->rows_data.size(), g.rows_data.size());
  CHECK(back->rows_data[0].runs[0].fg == Color::rgb(1, 2, 3));
  CHECK(back->rows_data[0].runs[0].bg == Color::indexed(9));
  CHECK_EQ(back->rows_data[0].runs[0].count, 4);
  CHECK_EQ(static_cast<unsigned>(back->rows_data[0].runs[0].attrs), attr::Bold);
}

TEST(web_wire_fails_on_an_unknown_tag_instead_of_skipping_it) {
  // L'INVERSE EXACT DE proto.cpp, ET C'EST VOULU. La-bas un tag inconnu est
  // saute, parce qu'un client et un demon peuvent avoir des ages differents.
  // Ici le moteur est TOUJOURS le meme binaire que le demon qui l'a lance :
  // un tag inconnu veut dire « ce processus n'est pas celui que j'ai lance ».
  FromEngineDecoder d;
  d.feed(enveloppe(200, "nimporte quoi"));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_viewport_over_the_ceiling) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1);            // tab
  w.u16(kMaxViewportCols + 1);
  w.u16(10);
  ToEngineDecoder d;
  d.feed(enveloppe(4 /* Viewport */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_when_a_grid_announces_more_rows_than_it_declares) {
  // LE CAS QUI PROTEGE LA MEMOIRE. Un moteur felon annonce 4 milliards de
  // rangees dans un corps de douze octets : si le decodeur reserve avant de
  // borner, il alloue des gigaoctets DANS LE DEMON avant de decouvrir qu'il
  // n'y a rien a lire.
  std::string corps;
  ByteSink w(corps);
  w.u32(1);          // tab
  w.u32(1);          // seq
  w.u16(10);         // cols
  w.u16(2);          // rows
  w.u32(0xFFFFFFFF); // nombre de rangees annonce
  FromEngineDecoder d;
  d.feed(enveloppe(1 /* Grid */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_when_a_row_carries_more_cells_than_the_grid_is_wide) {
  Grid g = petite_grille();
  g.rows_data[0].runs[0].count = 5;  // la grille fait 4 de large
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_row_index_outside_the_grid) {
  Grid g = petite_grille();
  g.rows_data[1].y = 7;  // la grille fait 2 de haut
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_a_zero_length_run) {
  Grid g = petite_grille();
  g.rows_data[0].runs[0].count = 0;
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_an_unknown_color_kind) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1); w.u32(1); w.u16(4); w.u16(1);
  w.u32(1);          // une rangee
  w.u16(0);          // y
  w.u32(1);          // une plage
  w.u32(static_cast<uint32_t>(U'x'));
  w.u8(9); w.u8(0); w.u8(0); w.u8(0); w.u8(0);   // ColorKind = 9 : inconnu
  w.u8(0); w.u8(0); w.u8(0); w.u8(0); w.u8(0);
  w.u16(0);          // attrs
  w.u16(1);          // count
  FromEngineDecoder d;
  d.feed(enveloppe(1, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_substitutes_replacement_for_a_surrogate_or_out_of_range_codepoint) {
  // SUBSTITUER, PAS ECHOUER, et c'est le §6.3 qui le dit : un point de code
  // illegal est une SALETE, pas une violation de protocole -- il ne doit pas
  // couter l'onglet. Ce qu'il ne doit pas faire, c'est atteindre Cell::ch,
  // ou View::put et char_width raisonneraient sur une valeur impossible.
  Grid g = petite_grille();
  g.rows_data[0].runs[0].ch = 0xD800;      // moitie de paire de substitution
  g.rows_data[1].runs[0].ch = 0x110000;    // au-dela du plan 16
  FromEngineDecoder d;
  d.feed(encode(FromEngine{g}));
  const auto got = d.next();
  REQUIRE(got.has_value());
  const Grid* back = std::get_if<Grid>(&*got);
  REQUIRE(back != nullptr);
  CHECK(back->rows_data[0].runs[0].ch == U'�');
  CHECK(back->rows_data[1].runs[0].ch == U'�');
  CHECK(!d.failed());
}

TEST(web_wire_fails_on_a_url_over_the_ceiling) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1);
  w.str(std::string(kMaxUrlBytes + 1, 'x'));
  ToEngineDecoder d;
  d.feed(enveloppe(3 /* Navigate */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_fails_on_trailing_bytes_inside_a_known_message) {
  std::string corps;
  ByteSink w(corps);
  w.u32(1);   // tab
  w.u8(0);    // un octet de trop
  ToEngineDecoder d;
  d.feed(enveloppe(8 /* Stop */, corps));
  CHECK(!d.next().has_value());
  CHECK(d.failed());
}

TEST(web_wire_ceiling_is_four_times_under_the_client_link) {
  // Le pair le MOINS fiable a le plafond le PLUS serre. Si quelqu'un aligne
  // un jour ces deux valeurs « par coherence », ce cas tombe et dit pourquoi.
  CHECK(web::kMaxMessageBytes * 4 == sshos::kMaxMessageBytes);
}
```

Run: `cmake --build build-release -j"$(nproc)" 2>&1 | tail -5`
Expected: **FAIL** — `fatal error: web/wire/wire.hpp: No such file or directory`.

- [ ] **Step 3 : écrire `src/web/wire/wire.hpp`**

```cpp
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
// de la spec navigateur donne quatre raisons verifiables de ne rien ajouter
// la-bas. La plus courte : sur le lien client, Decoder parse un pair
// authentifie par SO_PEERCRED ; ici, le demon parse des octets produits par
// LE SEUL PROCESSUS DU SYSTEME qui vient de digerer du HTML, du TLS et du
// JPEG venus d'Internet. C'est la frontiere la plus sensible du projet.

inline constexpr uint32_t kWireVersion = 1;

using TabId = uint32_t;

// PLAFONDS RECALCULES, PAS COPIES. Pire cas : 500 x 500 cellules a 20 octets
// -> 5 Mio, arrondi a 8 pour la marge. C'est QUATRE FOIS SOUS le plafond du
// lien client (32 Mio) : le pair le moins fiable a le plafond le plus serre.
// Au passage, ces deux bornes ferment un trou que proto.hpp documente sans le
// combler (« aucune borne sur cols/rows elles-memes »).
inline constexpr uint16_t kMaxViewportCols = 500;
inline constexpr uint16_t kMaxViewportRows = 500;
inline constexpr size_t kMaxMessageBytes = 8ull * 1024 * 1024;
inline constexpr size_t kMaxBufferBytes =
    kMaxMessageBytes + kFrameHeaderSize + (1ull * 1024 * 1024);
inline constexpr size_t kMaxUrlBytes = 64u * 1024u;
inline constexpr size_t kMaxTitleBytes = 4u * 1024u;

// Les huit bits definis par attr:: (render/cell.hpp). Un bit hors masque est
// un refus, pas un masquage : le moteur est le MEME BINAIRE que le demon, il
// n'a aucune raison legitime d'en poser un autre.
inline constexpr uint16_t kAttrMask = 0x00FF;

// ---------------------------------------------------------------- demon -> moteur
struct Open     { TabId tab = 0; };
struct Close    { TabId tab = 0; };
struct Navigate { TabId tab = 0; std::string url; };
struct Viewport { TabId tab = 0; uint16_t cols = 0; uint16_t rows = 0; };

// `in_seq` CROIT A CHAQUE GESTE, et le moteur le renvoie dans Status. C'est
// le seul moyen de distinguer « le moteur travaille » -- ce qui est son droit
// (§7) -- de « le moteur ne repond plus aux gestes », qui ne l'est pas.
struct KeyIn  { TabId tab = 0; uint32_t in_seq = 0; uint16_t key = 0; char32_t ch = 0; uint8_t mods = 0; };
struct MouseIn{ TabId tab = 0; uint32_t in_seq = 0; uint8_t action = 0; uint8_t button = 0;
                uint16_t x = 0; uint16_t y = 0; uint8_t mods = 0; };

struct Credit { TabId tab = 0; uint32_t seq = 0; };
struct Stop   { TabId tab = 0; };

using ToEngine = std::variant<Open, Close, Navigate, Viewport, KeyIn, MouseIn, Credit, Stop>;

// ---------------------------------------------------------------- moteur -> demon
// LA CELLULE DU FIL NE PORTE PAS `width`. View::put la recalcule par
// char_width et maintient l'invariant tete/continuation
// (render/surface.cpp). Un octet de moins, et surtout UNE SURFACE DE
// CONFIANCE DE MOINS : un moteur compromis ne peut pas corrompre la grille du
// bureau en mentant sur une largeur.
struct WireRun {
  char32_t ch = U' ';
  Color fg = Color::def();
  Color bg = Color::def();
  uint16_t attrs = 0;
  // `count` compte des REPETITIONS DU GLYPHE, pas des colonnes. Un glyphe
  // pleine chasse en couvre deux : la largeur reelle d'une plage vaut donc
  // char_width(ch) * count, et c'est cette valeur-la que le decodeur borne.
  // L'autre convention -- compter les colonnes -- obligerait a couper une
  // plage de kanjis en deux a chaque glyphe, pour rien.
  uint16_t count = 1;
};

struct WireRow {
  uint16_t y = 0;
  std::vector<WireRun> runs;
};

// UNE GRILLE COMPLETE, JAMAIS UN DIFF. Le demon possede deja le seul diffeur
// du projet ; un second etage differentiel serait un etat a garder
// synchronise de part et d'autre d'une frontiere faillible -- la forme exacte
// du seul gel silencieux et definitif que ce projet ait rencontre. Une grille
// pleine perdue est reparee par la suivante ; un diff perdu ne se repare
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
  uint32_t in_seq = 0;  // le dernier in_seq TRAITE -- l'echo du §7
  std::string title;
  std::string url;
};

using FromEngine = std::variant<Grid, Status>;

std::string encode(const ToEngine& m);
std::string encode(const FromEngine& m);

// LES DEUX DECODEURS ECHOUENT SUR UN TAG INCONNU, a l'inverse exact de
// sshos::Decoder qui le saute. Ce n'est pas une incoherence a « reparer » :
// la-bas, un client et un demon peuvent avoir des ages differents et la
// compatibilite ascendante est voulue ; ici le moteur est TOUJOURS le meme
// binaire que le demon qui l'a lance, donc un tag inconnu veut dire « ce
// processus n'est pas celui que j'ai lance ». Voir le §6.1 de la spec avant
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
```

- [ ] **Step 4 : écrire `src/web/wire/wire.cpp`**

Les deux `encode()` sont des `std::visit` **exhaustifs** : ajouter une alternative au
variant sans lui donner de branche d'encodage **ne compile plus**.

```cpp
#include "web/wire/wire.hpp"

#include "common/overloaded.hpp"
#include "common/wirebuf.hpp"

namespace sshos::web {
namespace {

enum class ToTag : uint8_t {
  Open = 1, Close = 2, Navigate = 3, Viewport = 4,
  KeyIn = 5, MouseIn = 6, Credit = 7, Stop = 8,
};

enum class FromTag : uint8_t { Grid = 1, Status = 2 };

void put_color(ByteSink& w, const Color& c) {
  w.u8(static_cast<uint8_t>(c.kind));
  w.u8(c.idx);
  w.u8(c.r);
  w.u8(c.g);
  w.u8(c.b);
}

// Rend false si le pair a annonce un ColorKind qui n'existe pas. `enum class`
// + refus explicite : un entier nu confondrait un jour SGR 39 avec la couleur
// indexee 7, c'est deja ecrit en face de ColorKind (render/cell.hpp).
[[nodiscard]] bool get_color(ByteReader& r, Color& out) {
  const uint8_t kind = r.u8();
  if (kind > static_cast<uint8_t>(ColorKind::Rgb)) return false;
  out.kind = static_cast<ColorKind>(kind);
  out.idx = r.u8();
  out.r = r.u8();
  out.g = r.u8();
  out.b = r.u8();
  return true;
}

std::string envelope(uint8_t tag, const std::string& body) {
  std::string out;
  ByteSink w(out);
  w.u8(tag);
  w.u32(static_cast<uint32_t>(body.size()));
  out += body;
  return out;
}

}  // namespace

std::string encode(const ToEngine& m) {
  std::string b;
  ByteSink w(b);
  uint8_t tag = 0;
  // std::visit EXHAUSTIF : pas de `default`, pas de `auto&&`. Ajouter un
  // message sans l'encoder ne compile pas, et le compilateur nomme le type.
  std::visit(overloaded{
                 [&](const Open& x) { tag = static_cast<uint8_t>(ToTag::Open); w.u32(x.tab); },
                 [&](const Close& x) { tag = static_cast<uint8_t>(ToTag::Close); w.u32(x.tab); },
                 [&](const Navigate& x) {
                   tag = static_cast<uint8_t>(ToTag::Navigate);
                   w.u32(x.tab);
                   w.str(x.url);
                 },
                 [&](const Viewport& x) {
                   tag = static_cast<uint8_t>(ToTag::Viewport);
                   w.u32(x.tab); w.u16(x.cols); w.u16(x.rows);
                 },
                 [&](const KeyIn& x) {
                   tag = static_cast<uint8_t>(ToTag::KeyIn);
                   w.u32(x.tab); w.u32(x.in_seq); w.u16(x.key);
                   w.u32(static_cast<uint32_t>(x.ch)); w.u8(x.mods);
                 },
                 [&](const MouseIn& x) {
                   tag = static_cast<uint8_t>(ToTag::MouseIn);
                   w.u32(x.tab); w.u32(x.in_seq); w.u8(x.action); w.u8(x.button);
                   w.u16(x.x); w.u16(x.y); w.u8(x.mods);
                 },
                 [&](const Credit& x) {
                   tag = static_cast<uint8_t>(ToTag::Credit);
                   w.u32(x.tab); w.u32(x.seq);
                 },
                 [&](const Stop& x) { tag = static_cast<uint8_t>(ToTag::Stop); w.u32(x.tab); },
             },
             m);
  return envelope(tag, b);
}

std::string encode(const FromEngine& m) {
  std::string b;
  ByteSink w(b);
  uint8_t tag = 0;
  std::visit(overloaded{
                 [&](const Grid& g) {
                   tag = static_cast<uint8_t>(FromTag::Grid);
                   w.u32(g.tab); w.u32(g.seq); w.u16(g.cols); w.u16(g.rows);
                   w.u32(static_cast<uint32_t>(g.rows_data.size()));
                   for (const WireRow& row : g.rows_data) {
                     w.u16(row.y);
                     w.u32(static_cast<uint32_t>(row.runs.size()));
                     for (const WireRun& run : row.runs) {
                       w.u32(static_cast<uint32_t>(run.ch));
                       put_color(w, run.fg);
                       put_color(w, run.bg);
                       w.u16(run.attrs);
                       w.u16(run.count);
                     }
                   }
                 },
                 [&](const Status& s) {
                   tag = static_cast<uint8_t>(FromTag::Status);
                   w.u32(s.tab); w.u32(s.in_seq);
                   w.str(s.title); w.str(s.url);
                 },
             },
             m);
  return envelope(tag, b);
}

std::optional<ToEngine> ToEngineDecoder::next() {
  const std::optional<Frame> f = frames_.peek();
  if (!f) return std::nullopt;

  ByteReader r(f->body);
  std::optional<ToEngine> out;

  switch (static_cast<ToTag>(f->tag)) {
    case ToTag::Open:  { Open x;  x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::Close: { Close x; x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::Stop:  { Stop x;  x.tab = r.u32(); out = ToEngine{x}; break; }
    case ToTag::Navigate: {
      Navigate x;
      x.tab = r.u32();
      x.url = r.str();
      if (x.url.size() > kMaxUrlBytes) { frames_.fail(); return std::nullopt; }
      out = ToEngine{std::move(x)};
      break;
    }
    case ToTag::Viewport: {
      Viewport x;
      x.tab = r.u32(); x.cols = r.u16(); x.rows = r.u16();
      if (x.cols > kMaxViewportCols || x.rows > kMaxViewportRows) {
        frames_.fail();
        return std::nullopt;
      }
      out = ToEngine{x};
      break;
    }
    case ToTag::KeyIn: {
      KeyIn x;
      x.tab = r.u32(); x.in_seq = r.u32(); x.key = r.u16();
      x.ch = static_cast<char32_t>(r.u32()); x.mods = r.u8();
      out = ToEngine{x};
      break;
    }
    case ToTag::MouseIn: {
      MouseIn x;
      x.tab = r.u32(); x.in_seq = r.u32(); x.action = r.u8(); x.button = r.u8();
      x.x = r.u16(); x.y = r.u16(); x.mods = r.u8();
      out = ToEngine{x};
      break;
    }
    case ToTag::Credit: {
      Credit x;
      x.tab = r.u32(); x.seq = r.u32();
      out = ToEngine{x};
      break;
    }
    default:
      // TAG INCONNU = ECHEC. Voir le commentaire de la classe (wire.hpp).
      frames_.fail();
      return std::nullopt;
  }

  if (!r.exhausted()) { frames_.fail(); return std::nullopt; }
  frames_.consume();
  return out;
}

std::optional<FromEngine> FromEngineDecoder::next() {
  const std::optional<Frame> f = frames_.peek();
  if (!f) return std::nullopt;

  ByteReader r(f->body);
  std::optional<FromEngine> out;

  switch (static_cast<FromTag>(f->tag)) {
    case FromTag::Grid: {
      Grid g;
      g.tab = r.u32(); g.seq = r.u32(); g.cols = r.u16(); g.rows = r.u16();
      if (g.cols > kMaxViewportCols || g.rows > kMaxViewportRows) {
        frames_.fail();
        return std::nullopt;
      }
      const uint32_t nrows = r.u32();
      // BORNER AVANT DE RESERVER. Un moteur felon qui annonce 4 milliards de
      // rangees dans un corps de douze octets ferait allouer des gigaoctets
      // DANS LE DEMON avant qu'on decouvre qu'il n'y a rien a lire. Le
      // plafond de l'enveloppe ne suffit pas : il borne les octets RECUS, pas
      // ce qu'on en deduit.
      if (!r.ok() || nrows > g.rows) { frames_.fail(); return std::nullopt; }
      g.rows_data.reserve(nrows);
      for (uint32_t i = 0; i < nrows; ++i) {
        WireRow row;
        row.y = r.u16();
        const uint32_t nruns = r.u32();
        if (!r.ok() || row.y >= g.rows || nruns > g.cols) {
          frames_.fail();
          return std::nullopt;
        }
        row.runs.reserve(nruns);
        uint32_t largeur = 0;
        for (uint32_t k = 0; k < nruns; ++k) {
          WireRun run;
          const uint32_t cp = r.u32();
          // SUBSTITUER, PAS ECHOUER (§6.3) : un point de code illegal est une
          // salete, pas une violation -- il ne doit pas couter l'onglet. Mais
          // il ne doit pas non plus atteindre Cell::ch, ou char_width et
          // View::put raisonneraient sur une valeur impossible.
          run.ch = (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
                       ? U'�'
                       : static_cast<char32_t>(cp);
          if (!get_color(r, run.fg) || !get_color(r, run.bg)) {
            frames_.fail();
            return std::nullopt;
          }
          run.attrs = r.u16();
          run.count = r.u16();
          if (!r.ok() || run.count == 0 || (run.attrs & ~kAttrMask) != 0) {
            frames_.fail();
            return std::nullopt;
          }
          // char_width, PAS run.count : voir la convention en face de
          // WireRun. Borner sur le compte nu laisserait une rangee de glyphes
          // pleine chasse deborder de la grille qu'elle declare.
          largeur += static_cast<uint32_t>(char_width(run.ch)) * run.count;
          if (largeur > g.cols) { frames_.fail(); return std::nullopt; }
          row.runs.push_back(run);
        }
        g.rows_data.push_back(std::move(row));
      }
      out = FromEngine{std::move(g)};
      break;
    }
    case FromTag::Status: {
      Status s;
      s.tab = r.u32(); s.in_seq = r.u32();
      s.title = r.str(); s.url = r.str();
      if (s.title.size() > kMaxTitleBytes || s.url.size() > kMaxUrlBytes) {
        frames_.fail();
        return std::nullopt;
      }
      out = FromEngine{std::move(s)};
      break;
    }
    default:
      frames_.fail();
      return std::nullopt;
  }

  if (!r.exhausted()) { frames_.fail(); return std::nullopt; }
  frames_.consume();
  return out;
}

}  // namespace sshos::web
```

- [ ] **Step 5 : constater le vert, puis prouver que le garde du compilateur mord**

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_wire`
Expected: **PASS**, 13 cas.

Puis la vérification qui compte, à faire **et à défaire** :

```cpp
// dans wire.hpp, temporairement :
struct EssaiWire { TabId tab = 0; };
using ToEngine = std::variant<Open, Close, Navigate, Viewport, KeyIn, MouseIn,
                              Credit, Stop, EssaiWire>;
```

Run: `cmake --build build-release -j"$(nproc)" 2>&1 | grep -c 'no matching function'`
Expected: **non nul** — le compilateur refuse `encode()` en nommant
`const sshos::web::EssaiWire&`. **Retirer `EssaiWire` immédiatement.** C'est la même épreuve
que celle qui a fermé le défaut n° 16 (le collage) ; sans elle, le `std::visit` n'est qu'une
écriture élégante dont personne n'a vérifié qu'elle gardait quelque chose.

- [ ] **Step 6 : le fuzz d'aller-retour**

Créer `tests/test_web_wire_fuzz.cpp`. Deux propriétés, aucune graine tirée de l'horloge :

```cpp
#include "web/wire/wire.hpp"

#include <cstdint>
#include <string>

#include "harness.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// xorshift64*, JAMAIS rand() ni l'horloge : un echec doit se rejouer depuis
// sa seule graine.
struct Rng {
  uint64_t s;
  uint64_t next() {
    s ^= s >> 12; s ^= s << 25; s ^= s >> 27;
    return s * 0x2545F4914F6CDD1DULL;
  }
  uint32_t below(uint32_t n) { return static_cast<uint32_t>(next() % n); }
};

size_t iterations() {
  // TERMOS_FUZZ_ITERS=1000000 a la demande ; borne dans la suite normale,
  // qui doit rester une suite.
  if (const char* e = ::getenv("TERMOS_FUZZ_ITERS")) {
    const long n = std::strtol(e, nullptr, 10);
    if (n > 0) return static_cast<size_t>(n);
  }
  return 2000;
}

}  // namespace

TEST(web_wire_fuzz_roundtrips_random_grids) {
  Rng rng{0x9E3779B97F4A7C15ULL};
  for (size_t it = 0; it < iterations(); ++it) {
    Grid g;
    g.tab = rng.next() & 0xFFFF;
    g.seq = rng.next() & 0xFFFF;
    g.cols = static_cast<uint16_t>(1 + rng.below(kMaxViewportCols));
    g.rows = static_cast<uint16_t>(1 + rng.below(16));
    for (uint16_t y = 0; y < g.rows; ++y) {
      WireRow row;
      row.y = y;
      uint32_t reste = g.cols;
      while (reste > 0) {
        WireRun run;
        run.count = static_cast<uint16_t>(1 + rng.below(reste));
        run.ch = static_cast<char32_t>(0x20 + rng.below(0x60));
        run.fg = Color::rgb(static_cast<uint8_t>(rng.next()), static_cast<uint8_t>(rng.next()),
                            static_cast<uint8_t>(rng.next()));
        run.bg = Color::indexed(static_cast<uint8_t>(rng.next()));
        run.attrs = static_cast<uint16_t>(rng.next() & kAttrMask);
        reste -= run.count;
        row.runs.push_back(run);
      }
      g.rows_data.push_back(std::move(row));
    }

    FromEngineDecoder d;
    d.feed(encode(FromEngine{g}));
    const auto got = d.next();
    REQUIRE(got.has_value());
    const Grid* back = std::get_if<Grid>(&*got);
    REQUIRE(back != nullptr);
    REQUIRE_EQ(back->rows_data.size(), g.rows_data.size());
    for (size_t y = 0; y < g.rows_data.size(); ++y) {
      REQUIRE_EQ(back->rows_data[y].runs.size(), g.rows_data[y].runs.size());
      for (size_t k = 0; k < g.rows_data[y].runs.size(); ++k) {
        const WireRun& a = g.rows_data[y].runs[k];
        const WireRun& b = back->rows_data[y].runs[k];
        REQUIRE(a.ch == b.ch && a.count == b.count && a.attrs == b.attrs);
        REQUIRE(a.fg == b.fg && a.bg == b.bg);
      }
    }
  }
}

TEST(web_wire_fuzz_never_crashes_on_mutated_bytes) {
  // LA PROPRIETE, ET ELLE SUFFIT : sur des octets abimes, le decodeur rend
  // un message ou echoue -- il ne lit jamais hors bornes, n'alloue jamais
  // sans borne, et ne sort jamais autrement que par ces deux portes. C'est
  // sous ASan/UBSan que ce cas gagne sa vie.
  Grid g;
  g.tab = 1; g.seq = 1; g.cols = 8; g.rows = 2;
  for (uint16_t y = 0; y < 2; ++y) {
    WireRow row;
    row.y = y;
    row.runs.push_back(WireRun{U'x', Color::def(), Color::def(), 0, 8});
    g.rows_data.push_back(std::move(row));
  }
  const std::string sain = encode(FromEngine{g});

  Rng rng{0x123456789ABCDEFULL};
  for (size_t it = 0; it < iterations(); ++it) {
    std::string abime = sain;
    const uint32_t combien = 1 + rng.below(4);
    for (uint32_t k = 0; k < combien; ++k) {
      abime[rng.below(static_cast<uint32_t>(abime.size()))] =
          static_cast<char>(rng.next() & 0xFF);
    }
    FromEngineDecoder d;
    d.feed(abime);
    while (d.next().has_value()) {
    }
    CHECK(true);  // ne pas planter EST la propriete
  }
}
```

Run: `cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests web_wire_fuzz`
Expected: **PASS** sous ASan + UBSan. ⚠️ En Release seul, ce cas ne vaut presque rien : c'est
le sanitizer qui est l'oracle.

- [ ] **Step 7 : écrire `tools/couches.py`, et l'éprouver contre une réponse connue**

Le §5 de la spec pose **trois arêtes interdites** qui portent tout le poids de la carte :
`web/js` ne connaît pas `web/dom` · `web/dom` ne connaît pas `web/html` · `apps/browser` ne
connaît pas `web/engine`. Aucune n'est encore violable au J1 — c'est exactement pour ça
qu'il faut poser le garde **maintenant**, pendant qu'il est vert et qu'on peut l'éprouver.

```python
#!/usr/bin/env python3
"""Le garde de la regle de couches de src/web/ (§5 de la spec navigateur).

Frere de tools/balayage.py, et il herite de sa lecon la plus chere : UN OUTIL
DE VERIFICATION QU'ON N'EPROUVE PAS DERIVE. balayage.py a menti deux fois. Ce
script porte donc `--racine` pour etre rejoue contre un arbre dont on connait
la reponse, et `--essai` qui fabrique une violation en memoire et verifie
qu'elle ressort.

CE QU'IL LIT : les `#include "..."` de chaque fichier de src/, rien d'autre.
Il ne compile pas, il ne suit pas les inclusions transitives -- c'est
delibere : une arete interdite se franchit en ECRIVANT un include, et c'est
cette ligne-la qu'on veut voir.

ANGLES MORTS, a connaitre avant de le croire :
  - une inclusion TRANSITIVE (a -> b -> c) n'est pas vue ; c'est la regle du
    projet d'inclure ce dont on se sert, pas un trou a boucher ici ;
  - un include ecrit en <chevrons> n'est pas vu (le projet n'en ecrit pas
    pour ses propres en-tetes) ;
  - un include commente est vu comme un vrai. Faux positif assume : il est
    plus sur de crier sur une ligne morte que de se taire sur une vivante.
"""
```

Le corps du script : pour chaque fichier de `src/`, extraire les
`#include "<couche>/…"`, en déduire la couche du fichier depuis son chemin, et refuser toute
paire présente dans `INTERDIT`. `--strict` sort **1** au premier refus.

```python
INTERDIT = {
    ("web/js", "web/dom"),
    ("web/dom", "web/html"),
    ("apps/browser", "web/engine"),
}

# AUCUNE APPLICATION DE CE PROJET N'INCLUT daemon/ -- verifie le 21 aout 2026 :
# apps/ inclut apps, vt, render, common, app, pty et input, et rien d'autre.
# Le catalogue est la seule entorse deliberee a la regle de dependance, et il
# le dit lui-meme ; c'est donc LUI qui resout daemon_exe_path() pour le
# navigateur, pas l'application.
INTERDIT.add(("apps/browser", "daemon"))

# EXCEPTIONS NOMMEES, avec leur raison. Une exception qu'on ne peut pas lire
# devient une regle qu'on ne peut pas defendre.
EXEMPTE = {
    # Le moteur ouvre son propre journal (§7 de la spec). `Journal` est de
    # l'infrastructure qui vit sous daemon/ pour des raisons historiques -- le
    # demon a ete le premier a en avoir besoin. Le correctif propre est de le
    # promouvoir dans common/, comme oom.hpp et paths.hpp ; il est DIFFERE,
    # pas oublie.
    ("web/renderer", "daemon"): "Journal, a promouvoir dans common/ (dette notee)",
}
```

**L'épreuve, à faire et à consigner :**

```bash
python3 tools/couches.py --strict            # doit sortir 0, aucun candidat
python3 tools/couches.py --essai             # doit sortir non nul et NOMMER l'arete
```

⚠️ **Si `--essai` sort 0, le script est cassé, pas l'arbre.** C'est précisément l'erreur qui
a rendu `balayage.py` faux deux fois, et le §9 bis de `REPRISE.md` en porte les deux
démonstrations.

- [ ] **Step 8 : campagne de mutation**

```bash
cp tools/mutation.py /var/tmp/camp_t1.py
# FILES = ["src/web/wire/wire.cpp"]
# FILTERS = ["web_wire"]
DRY=1 python3 /var/tmp/camp_t1.py
python3 -u /var/tmp/camp_t1.py > /var/tmp/camp_t1.log
```

**Prédiction, pour lire la campagne** (§15.8) : taux de mise à mort élevé sur l'encodage
— l'aller-retour mord tout — et **plus bas sur les chemins de REFUS**. C'est là que les
survivantes enseigneront quelque chose : chaque borne dont le retrait ne casse rien est une
borne que personne ne teste.

- [ ] **Step 9 : commit**

```bash
git add src/common/overloaded.hpp src/daemon/session.cpp \
        src/web/wire/wire.hpp src/web/wire/wire.cpp tools/couches.py \
        tests/test_web_wire.cpp tests/test_web_wire_fuzz.cpp
git commit -m "feat(web): le protocole du lien moteur, strict la ou proto.cpp est tolerant"
```

---

# Tâche 2 — `spawn_engine()` : le lancement durci du moteur

**Contexte.** Le §7 de la spec donne le patron : **`launch_updater` (`session.cpp`), un
`fork()` simple**. ⚠️ **Surtout pas `spawn_detached`** : son double `fork` rend le pid de
l'**intermédiaire**, et un enfant à surveiller doit être récoltable par le `waitpid(-1)` de
`reap_children`. C'est le défaut qui faisait retomber `Applying` une milliseconde après le
clic pendant que la compilation tournait hors radar.

> 🔴 **PIÈGE D'ENVIRONNEMENT, MESURÉ SUR CETTE MACHINE LE 21 AOÛT 2026.**
> `setrlimit(RLIMIT_NPROC, 0)` **réussit et n'empêche pourtant pas `fork()`** ici : l'arbre
> de développement tourne en **root avec `CAP_SYS_RESOURCE`** (`CapEff =
> 000001ffffffffff`), et le noyau saute la vérification NPROC pour un processus capable.
> Mesure brute : `setrlimit` accepté, puis `fork()` réussi.
>
> **Conséquence pour les tests, et elle n'est pas négociable :** un cas qui asserte
> « `fork()` échoue » serait **rouge ici et vert chez l'utilisateur**. Le réflexe serait de
> l'affaiblir jusqu'à ce qu'il passe — et on obtiendrait un test qui passe pour une
> mauvaise raison, sur la ligne de durcissement la plus sensible du lancement. Ce que le
> **code** doit faire, c'est *poser* la limite ; l'*appliquer* est l'affaire du noyau. C'est
> donc la pose qu'on mesure, dans `/proc/self/limits`.
>
> ⚠️ `RLIMIT_AS`, `RLIMIT_FSIZE` et `RLIMIT_CORE` **ne sont pas concernés** : ce sont des
> limites par processus, appliquées quelles que soient les capacités. Seul `NPROC`, qui
> compte les processus d'un **uid**, se laisse contourner par `CAP_SYS_RESOURCE`.

**Pourquoi cette tâche est séparée de la tranche verticale.** Sept réglages y sont posés
entre `fork()` et `execve()`, dont trois de sécurité, et **chacun se teste**. Un relecteur
peut légitimement rejeter ce fichier tout en approuvant l'`App` qui s'en sert ; c'est
exactement le critère de découpe.

**Files:**
- Create: `src/common/errmsg.hpp`
- Modify: `src/pty/pty.cpp` (retire sa copie locale de `strerror_fr`)
- Modify: `src/common/oom.hpp`, `src/common/oom.cpp` (ajout de `sacrifice_to_oom()`)
- Create: `src/apps/browser/spawn.hpp`, `src/apps/browser/spawn.cpp`
- Test: `tests/test_browser_spawn.cpp`

**Interfaces:**
- Consumes: `sshos::Fd` (`common/fd.hpp`), `sshos::drop_oom_protection()` (`common/oom.hpp`).
- Produces:
  - `std::string sshos::strerror_fr(int errnum)`
  - `sshos::kOomSacrificial` (= 500), `bool sshos::sacrifice_to_oom()`
  - `struct sshos::EngineProc { pid_t pid; Fd sock; std::string error; bool ok() const; }`
  - `[[nodiscard]] EngineProc sshos::spawn_engine(const std::string& exe,
     std::vector<std::string> args = {"--web-renderer"});`

---

- [ ] **Step 1 : écrire les tests, et voir le rouge**

Créer `tests/test_browser_spawn.cpp`. **Chaque réglage du §7 a son cas**, et chacun se lit
depuis l'enfant lui-même par le descripteur 3 — ce qui prouve du même coup que le
socketpair arrive bien là.

```cpp
#include "apps/browser/spawn.hpp"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>

#include "harness.hpp"

using namespace sshos;

namespace {

// REQUIRE fait un `return;` NU : toute liberation de fin de fonction est
// sautee. Un enfant non recolte devient un zombie que le waitpid(-1) de
// test_daemon.cpp ramassera, et le try_reap() qui l'attendait recevra ECHILD
// POUR TOUJOURS -- mesure : un echec sur quatre lancements.
struct WaitGuard {
  pid_t pid;
  ~WaitGuard() {
    if (pid <= 0) return;
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
  }
};

// Lit tout ce que l'enfant ecrit sur le descripteur 3, jusqu'a l'EOF.
std::string lire_tout(int fd) {
  std::string out;
  char buf[512];
  for (;;) {
    const ssize_t n = ::read(fd, buf, sizeof buf);
    if (n > 0) { out.append(buf, static_cast<size_t>(n)); continue; }
    if (n < 0 && errno == EINTR) continue;
    return out;
  }
}

// Fait dire a l'enfant une ligne de son propre /proc, par le descripteur 3.
std::string ce_que_lenfant_voit(const std::string& commande) {
  EngineProc p = spawn_engine("/bin/sh", {"-c", commande});
  if (!p.ok()) return "SPAWN: " + p.error;
  WaitGuard g{p.pid};
  return lire_tout(p.sock.get());
}

}  // namespace

TEST(browser_spawn_reports_a_failed_exec_instead_of_leaving_an_empty_window) {
  // LE TUBE D'ERRNO EXISTE POUR CE CAS-LA, ET POUR LUI SEUL. Sans lui, un
  // execve rate ne se decouvre que par une fenetre vide : le fork a reussi,
  // le socketpair existe, et personne n'ecrit jamais dedans.
  EngineProc p = spawn_engine("/chemin/qui/nexiste/pas/termos");
  CHECK(!p.ok());
  CHECK(p.error.find("/chemin/qui/nexiste/pas/termos") != std::string::npos);
  CHECK(p.pid <= 0);
  CHECK(!p.sock.valid());
}

TEST(browser_spawn_hands_the_socket_to_the_child_on_descriptor_three) {
  const std::string vu = ce_que_lenfant_voit("printf pong >&3");
  CHECK_EQ(vu, std::string("pong"));
}

TEST(browser_spawn_clears_the_inherited_signal_mask) {
  // LE MASQUE SURVIT A EXECVE, et le demon bloque SIGTERM/INT/CHLD pour son
  // signalfd. Sans le retablissement, le moteur heriterait de SIGCHLD bloque
  // -- et un moteur qui ne peut pas recolter ses propres enfants est un
  // moteur qui accumule des zombies pour la vie du bureau.
  sigset_t bloque;
  sigemptyset(&bloque);
  sigaddset(&bloque, SIGTERM);
  sigaddset(&bloque, SIGCHLD);
  sigset_t avant;
  REQUIRE_EQ(::sigprocmask(SIG_BLOCK, &bloque, &avant), 0);

  // ⚠️ AUCUN EXECUTABLE EXTERNE DANS CETTE COMMANDE, et c'est la seule chose
  // qui rend ce cas valable. La premiere redaction de ce plan disait
  // `grep ^SigBlk /proc/self/status >&3` -- et la campagne de mutation de la
  // tache 2 a montre qu'elle passait TOUJOURS, meme avec le retablissement du
  // masque RETIRE du code de production. Raison mesuree a strace : avant
  // d'exec() une commande EXTERNE, `dash` remet lui-meme son propre masque a
  // zero, pour ses propres enfants et sans aucun rapport avec notre code. Le
  // cas ne mesurait donc pas notre reglage, il mesurait le menage de dash.
  //
  // `while`, `read`, `case`, `printf` et la redirection sont des BUILTINS :
  // rien n'est exec(), donc c'est bien le masque de dash LUI-MEME, herite
  // directement de spawn_engine(), qui est lu.
  //
  // La lecon depasse ce cas : sur un test qui passe par un shell, LE VEHICULE
  // PEUT ANNULER CE QU'ON MESURE. C'est le §9 de REPRISE.md, une entree de
  // plus.
  const std::string vu = ce_que_lenfant_voit(
      "while read -r l; do case \"$l\" in "
      "SigBlk:*) printf '%s' \"$l\" >&3;; esac; done < /proc/self/status");

  ::sigprocmask(SIG_SETMASK, &avant, nullptr);

  // SigBlk s'ecrit en hexadecimal sur 16 chiffres ; « tout a zero » est la
  // seule reponse acceptable.
  CHECK(vu.find("0000000000000000") != std::string::npos);
}

TEST(browser_spawn_puts_the_engine_in_its_own_session) {
  // setsid() : pour qu'un SIGKILL au GROUPE atteigne tout ce que le moteur a
  // pu engendrer, et rien d'autre.
  EngineProc p = spawn_engine("/bin/sh", {"-c", "printf x >&3; sleep 5"});
  REQUIRE(p.ok());
  WaitGuard g{p.pid};
  char c = 0;
  REQUIRE_EQ(::read(p.sock.get(), &c, 1), static_cast<ssize_t>(1));  // il a demarre
  CHECK_EQ(::getsid(p.pid), p.pid);
  ::kill(-p.pid, SIGKILL);   // au GROUPE : c'est ce que setsid rend possible
}

TEST(browser_spawn_makes_the_engine_the_first_to_be_sacrificed) {
  // LE DEMON EST A -1000 ET LE REGLAGE S'HERITE. Le moteur digere du HTML, du
  // TLS et du JPEG venus d'Internet : quand la memoire manque, c'est LUI qui
  // doit tomber, pas le bureau qui porte les terminaux ouverts.
  //
  // Detail qui rassure : REMONTER un oom_score_adj ne demande aucune
  // capacite -- seule la descente exige CAP_SYS_RESOURCE. Ce reglage-ci
  // reussit donc partout, y compris dans un conteneur restreint.
  const std::string vu = ce_que_lenfant_voit("cat /proc/self/oom_score_adj >&3");
  CHECK_EQ(vu.substr(0, 3), std::string("500"));
}

TEST(browser_spawn_forbids_the_engine_from_gaining_privileges) {
  const std::string vu = ce_que_lenfant_voit("grep ^NoNewPrivs /proc/self/status >&3");
  CHECK(vu.find("1") != std::string::npos);
}

TEST(browser_spawn_sets_the_process_limit_to_zero) {
  // RLIMIT_NPROC = 0 : un moteur compromis ne doit pas pouvoir engendrer quoi
  // que ce soit -- ni un shell, ni un second moteur.
  //
  // ⚠️ CE CAS ASSERTE QUE LA LIMITE EST POSÉE, PAS QUE `fork()` ÉCHOUE, et la
  // distinction vient d'une MESURE faite sur cette machine le 21 août 2026 :
  //
  //     uid effectif 0, CapEff = 000001ffffffffff (CAP_SYS_RESOURCE présente)
  //     -> setrlimit(RLIMIT_NPROC, 0) réussit, puis fork() RÉUSSIT QUAND MÊME
  //
  // Le noyau saute la vérification NPROC pour un processus qui porte
  // CAP_SYS_RESOURCE, ce qui est le cas de tout root en conteneur -- donc de
  // l'arbre de développement de ce projet. Un cas qui asserterait « fork()
  // échoue » serait ROUGE ici et VERT chez l'utilisateur, et le premier
  // réflexe serait de l'affaiblir jusqu'à ce qu'il passe : on aurait alors un
  // test qui passe pour une mauvaise raison, sur la ligne de durcissement la
  // plus sensible du lancement.
  //
  // Ce que le CODE doit faire, c'est poser la limite ; l'appliquer est
  // l'affaire du noyau. C'est donc exactement ça qu'on mesure, et
  // `/proc/self/limits` le dit sans ambiguïté.
  // La ligne vaut « Max processes  <souple>  <dur>  processes », donc le
  // troisieme champ est la limite souple. On la fait extraire par l'enfant
  // lui-meme : decouper la ligne cote C++ ferait porter au test la forme
  // exacte d'un fichier de /proc, qui n'est pas ce qu'on veut verifier.
  const std::string vu =
      ce_que_lenfant_voit("awk '/^Max processes/{print $3}' /proc/self/limits >&3");
  CHECK_EQ(vu.substr(0, vu.find_first_of(" \n")), std::string("0"));
}

TEST(browser_spawn_keeps_our_end_of_the_socket_cloexec) {
  EngineProc p = spawn_engine("/bin/true");
  REQUIRE(p.ok());
  WaitGuard g{p.pid};
  const int flags = ::fcntl(p.sock.get(), F_GETFD);
  REQUIRE(flags >= 0);
  CHECK((flags & FD_CLOEXEC) != 0);
}

TEST(browser_spawn_child_is_reapable_by_a_plain_waitpid) {
  // LE POINT DE LA DECOUPE : un fork() SIMPLE, jamais spawn_detached. Le pid
  // rendu doit etre celui du vrai travail, sans quoi Host::watch_child
  // surveillerait un intermediaire mort en quelques millisecondes.
  EngineProc p = spawn_engine("/bin/true");
  REQUIRE(p.ok());
  int st = 0;
  pid_t vu = -1;
  while ((vu = ::waitpid(p.pid, &st, 0)) < 0 && errno == EINTR) {
  }
  CHECK_EQ(vu, p.pid);
  CHECK(WIFEXITED(st));
  CHECK_EQ(WEXITSTATUS(st), 0);
}
```

Run: `cmake --build build-release -j"$(nproc)" 2>&1 | tail -5`
Expected: **FAIL** — `fatal error: apps/browser/spawn.hpp: No such file or directory`.

- [ ] **Step 1 bis : sortir `strerror_fr` de `pty.cpp`**

⚠️ **`strerror_fr` n'est PAS une API partagée aujourd'hui** : c'est un helper d'une ligne
dans l'espace anonyme de `src/pty/pty.cpp` (l. 26). Le rapport d'erreur de `spawn_engine()`
en a besoin — et le recopier serait exactement la duplication silencieuse que ce projet
punit (défaut n° 9, `Files::display_label()` devenue une seconde copie de la règle de
nommage).

Créer `src/common/errmsg.hpp` :

```cpp
#pragma once

#include <cstring>
#include <string>

namespace sshos {

// LE MESSAGE D'UN errno, EN CHAINE. Une ligne, et elle a deux appelants :
// Pty::spawn, qui l'a ecrite, et spawn_engine, qui lance le moteur web.
//
// Elle sort de l'espace anonyme de pty.cpp plutot que d'y etre recopiee : ce
// projet a deja paye une duplication silencieuse de ce genre
// (Files::display_label, defaut n° 9 du §9 bis), et un helper d'une ligne est
// exactement ce qu'on recopie sans y penser.
//
// Le nom garde le suffixe `_fr` de l'origine, qui annonce que la sortie suit
// la locale du processus : sur ce projet, c'est du francais.
inline std::string strerror_fr(int errnum) {
  return std::string(std::strerror(errnum));
}

}  // namespace sshos
```

Dans `src/pty/pty.cpp` : retirer la ligne 26 et ajouter `#include "common/errmsg.hpp"`.

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests pty`
Expected: **PASS** — déplacement pur, la suite du pseudo-terminal est le filet.

- [ ] **Step 2 : ajouter `sacrifice_to_oom()` à `common/oom.{hpp,cpp}`**

Dans `oom.hpp`, sous `kOomProtected` :

```cpp
// LE MOTEUR WEB DOIT TOMBER EN PREMIER, et c'est une decision, pas un
// reglage. Il digere du HTML, du TLS et du JPEG venus d'Internet ; le demon,
// lui, porte toute la session avec ses terminaux ouverts. +500 place le
// moteur tres au-dessus de tout le reste dans le choix du noyau.
//
// REMONTER un oom_score_adj ne demande AUCUNE capacite -- seule la descente
// exige CAP_SYS_RESOURCE (voir le commentaire de protect_from_oom). Ce
// reglage-ci reussit donc meme la ou protect_from_oom echoue.
inline constexpr int kOomSacrificial = 500;

// Se declare sacrifiable. Subsume drop_oom_protection() : l'ecriture est
// absolue, pas relative. Rend false si le noyau refuse ou si /proc est
// absent -- l'echec n'est jamais fatal.
//
// SURE VIS-A-VIS DES SIGNAUX : n'alloue rien et n'utilise qu'open/write/close.
// Elle tourne entre fork() et execve().
bool sacrifice_to_oom();
```

Dans `oom.cpp`, à côté de ses deux sœurs :

```cpp
bool sacrifice_to_oom() {
  static_assert(kOomSacrificial == 500, "le litteral ci-dessous suit kOomSacrificial");
  constexpr char valeur[] = "500";
  return write_setting(valeur, sizeof valeur - 1);
}
```

- [ ] **Step 3 : écrire `src/apps/browser/spawn.hpp`**

```cpp
#pragma once

#include <sys/types.h>

#include <string>
#include <vector>

#include "common/fd.hpp"

namespace sshos {

// LE MOTEUR, SON PROCESSUS, ET NOTRE BOUT DU TUYAU.
struct EngineProc {
  pid_t pid = -1;
  Fd sock;              // notre extremite du socketpair
  std::string error;    // vide si tout va bien

  // PAS DE `pid > 0` ICI. Un lanceur de test rend un socketpair sans aucun
  // processus derriere -- ce qui est parfaitement utilisable -- et c'est le
  // pid, pas l'etat general, qu'on teste avant d'appeler watch_child().
  [[nodiscard]] bool ok() const { return error.empty() && sock.valid(); }
};

// LANCE `exe` AVEC `args`, DANS SON PROPRE PROCESSUS ET SA PROPRE SESSION.
//
// PATRON : launch_updater (src/daemon/session.cpp), un fork() SIMPLE.
// ⚠️ JAMAIS spawn_detached : son double fork rend le pid de l'INTERMEDIAIRE,
// qui meurt en quelques millisecondes ; le vrai travail, reparente a init, ne
// pourrait plus jamais etre recolte par le waitpid(-1) de reap_children --
// et Host::watch_child surveillerait un fantome.
//
// `args` a une valeur par defaut de PRODUCTION, et c'est deliberement ce
// sens-la : le chemin reel est le defaut, la variation n'existe que pour les
// tests. C'est le patron de GoldenPlatform, a l'envers de la couture
// dangereuse que le §15.6 de la spec met en garde.
//
// Rend un EngineProc dont `error` est vide en cas de succes. UN EXECVE RATE
// EST RAPPORTE : l'enfant ecrit son errno dans un tube CLOEXEC qu'un exec
// reussi referme tout seul. Sans ce tube, un exec rate ne se decouvre que par
// une fenetre qui reste vide -- le fork a reussi, le socketpair existe, et
// personne n'ecrit jamais dedans.
[[nodiscard]] EngineProc spawn_engine(const std::string& exe,
                                      std::vector<std::string> args = {"--web-renderer"});

}  // namespace sshos
```

- [ ] **Step 4 : écrire `src/apps/browser/spawn.cpp`**

L'ordre des sept gestes est celui du §7 de la spec, et il n'est pas arbitraire — chaque
commentaire dit ce que l'inversion coûterait.

```cpp
#include "apps/browser/spawn.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "common/errmsg.hpp"
#include "common/oom.hpp"

namespace sshos {
namespace {

// Le descripteur sur lequel le moteur trouve son tuyau. Une constante, parce
// que les deux bouts doivent s'accorder et que le moteur ne recoit aucun
// argument pour le lui dire.
constexpr int kEngineSocketFd = 3;

// Plafonds du bac a sable. Genereux : ils ne sont pas la pour regler la
// consommation d'un moteur normal, mais pour borner ce qu'un moteur COMPROMIS
// peut faire avant de mourir.
constexpr rlim_t kMaxAddressSpace = 2ull * 1024 * 1024 * 1024;  // 2 Gio
constexpr rlim_t kMaxFileSize = 0;                              // il n'ecrit rien
constexpr rlim_t kMaxCore = 0;

void borner(int quoi, rlim_t valeur) {
  struct rlimit lim {};
  lim.rlim_cur = valeur;
  lim.rlim_max = valeur;
  ::setrlimit(quoi, &lim);
}

}  // namespace

EngineProc spawn_engine(const std::string& exe, std::vector<std::string> args) {
  EngineProc out;

  int sv[2] = {-1, -1};
  if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) {
    out.error = "socketpair a echoue : " + strerror_fr(errno);
    return out;
  }

  // LE TUYAU DE RAPPORT : l'enfant y ecrit son errno si execve echoue, et un
  // exec REUSSI le referme tout seul, puisqu'il est CLOEXEC. Motif deja ecrit
  // et eprouve dans Pty::spawn.
  int report[2] = {-1, -1};
  if (::pipe2(report, O_CLOEXEC) != 0) {
    const std::string e = strerror_fr(errno);
    ::close(sv[0]);
    ::close(sv[1]);
    out.error = "pipe2 a echoue : " + e;
    return out;
  }

  // Les argv sont construits AVANT le fork : entre fork et execve, allouer
  // est interdit.
  std::vector<char*> raw;
  raw.reserve(args.size() + 2);
  raw.push_back(const_cast<char*>(exe.c_str()));
  for (std::string& a : args) raw.push_back(const_cast<char*>(a.c_str()));
  raw.push_back(nullptr);

  const pid_t pid = ::fork();
  if (pid < 0) {
    const std::string e = strerror_fr(errno);
    ::close(sv[0]); ::close(sv[1]);
    ::close(report[0]); ::close(report[1]);
    out.error = "fork a echoue : " + e;
    return out;
  }

  if (pid == 0) {
    // ---- ENFANT. Uniquement des fonctions sures vis-a-vis des signaux. ----

    // 1. LE MASQUE SURVIT A EXECVE, et le demon bloque SIGTERM/INT/CHLD pour
    //    son signalfd. Sans ce retablissement, le moteur heriterait de
    //    SIGCHLD bloque et accumulerait ses propres zombies.
    sigset_t vide;
    sigemptyset(&vide);
    ::sigprocmask(SIG_SETMASK, &vide, nullptr);

    // 2. UNE DISPOSITION SIG_IGN EST HERITEE A TRAVERS EXECVE (sonde du
    //    projet : SigIgn: 0000000000000001 avec, 0 sans).
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    const int signaux[] = {SIGPIPE, SIGHUP, SIGTERM, SIGINT, SIGCHLD};
    for (int sig : signaux) ::sigaction(sig, &dfl, nullptr);

    // 3. QUAND LA MEMOIRE MANQUE, C'EST LUI QUI TOMBE. Le -1000 du demon
    //    s'herite ; sacrifice_to_oom() ecrit une valeur ABSOLUE et subsume
    //    donc le drop.
    sacrifice_to_oom();

    // 4. SA PROPRE SESSION : pour qu'un SIGKILL au groupe atteigne tout ce
    //    que le moteur a pu engendrer, et rien d'autre.
    ::setsid();

    // 5. LE BAC A SABLE. NPROC = 0 : un moteur compromis ne doit pouvoir
    //    engendrer NI un shell, NI un second moteur.
    borner(RLIMIT_AS, kMaxAddressSpace);
    borner(RLIMIT_NPROC, 0);
    borner(RLIMIT_FSIZE, kMaxFileSize);
    borner(RLIMIT_CORE, kMaxCore);
    ::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);

    // 6. dup2 EFFACE FD_CLOEXEC, ET C'EST EXACTEMENT L'EFFET VOULU : tout le
    //    reste des descripteurs du demon nait CLOEXEC et disparait seul a
    //    l'execve. Celui-ci est le seul qui doit traverser.
    //
    // ⚠️ LE `close(sv[0])` VIENT AVANT LE `dup2`, ET L'ORDRE INVERSE EST UN
    // BOGUE -- il etait dans la premiere redaction de ce plan, et la tache 2
    // l'a trouve a l'execution (strace : « dash: 3: Bad file descriptor »).
    // Quand sv[0] vaut deja 3 -- ce qui arrive des que ce descripteur est le
    // premier libre, donc a peu pres a chaque appel dans un processus frais --
    // `dup2(sv[1], 3)` ferme sv[0] tout seul en reutilisant son numero, et le
    // `close(sv[0])` qui SUIVRAIT fermerait alors le tuyau flambant neuf. Le
    // fork et l'exec reussissent quand meme : l'enfant demarre simplement sans
    // rien sur le descripteur 3. Un defaut intermittent et silencieux.
    ::close(sv[0]);
    if (sv[1] != kEngineSocketFd) {
      ::dup2(sv[1], kEngineSocketFd);
      ::close(sv[1]);
    } else {
      // Deja au bon numero : il ne reste qu'a lui retirer son CLOEXEC, que
      // SOCK_CLOEXEC lui a pose a la creation.
      ::fcntl(kEngineSocketFd, F_SETFD, 0);
    }

    // 7. Ni entree, ni sortie, ni erreur : le moteur ne parle que par son
    //    tuyau et par son propre journal.
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      ::dup2(devnull, 0);
      ::dup2(devnull, 1);
      ::dup2(devnull, 2);
      if (devnull > 2) ::close(devnull);
    }

    ::execv(raw[0], raw.data());

    const int e = errno;
    const ssize_t ignore = ::write(report[1], &e, sizeof e);
    (void)ignore;
    ::_exit(127);
  }

  // ---- PARENT ----
  ::close(sv[1]);
  ::close(report[1]);

  int child_errno = 0;
  ssize_t got = 0;
  while ((got = ::read(report[0], &child_errno, sizeof child_errno)) < 0 &&
         errno == EINTR) {
  }
  ::close(report[0]);

  if (got == static_cast<ssize_t>(sizeof child_errno)) {
    // L'exec a echoue. L'enfant est deja mort ou sur le point de l'etre : on
    // le recolte ICI plutot que de le confier a Host::watch_child, qui
    // attendrait un moteur qui n'a jamais existe.
    ::close(sv[0]);
    int st = 0;
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    out.error = "impossible de lancer « " + exe + " » : " + strerror_fr(child_errno);
    return out;
  }

  out.pid = pid;
  out.sock.reset(sv[0]);
  return out;
}

}  // namespace sshos
```

- [ ] **Step 5 : constater le vert, en Release ET en Debug**

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests browser_spawn`
Expected: **PASS**, 9 cas.

Run: `cmake --build build-debug -j"$(nproc)" && ./build-debug/termos_tests browser_spawn`
Expected: **PASS**. ⚠️ Sous ASan, un `fork()` suivi de code non trivial est un endroit
classique de faux positif : si un cas devient instable ici, **le relancer avant de creuser**
(fil n° 1 du 19 août).

- [ ] **Step 6 : vérifier qu'aucun zombie n'est laissé derrière**

```bash
./build-release/termos_tests browser_spawn
ps -o stat= --ppid $$ | grep -c Z    # doit rendre 0
```

⚠️ Ce cas n'est pas décoratif : **tous les cas tournent dans le MÊME processus**, et ceux de
`test_daemon.cpp` appellent `reap_children()`, qui fait `waitpid(-1)`. Un zombie oublié ici
est ramassé là-bas, et le `try_reap()` qui l'attendait reçoit `ECHILD` **pour toujours** —
mesuré à un échec sur quatre lancements, sur un cas que personne n'avait touché.

- [ ] **Step 7 : campagne de mutation**

```bash
cp tools/mutation.py /var/tmp/camp_t2.py
# FILES = ["src/apps/browser/spawn.cpp", "src/common/oom.cpp"]
# FILTERS = ["browser_spawn", "oom"]
DRY=1 python3 /var/tmp/camp_t2.py
python3 -u /var/tmp/camp_t2.py > /var/tmp/camp_t2.log
```

Attendu : les sept réglages sont chacun mordus par leur cas. **Une survivante ici est une
ligne de durcissement que personne ne vérifie** — c'est-à-dire du théâtre de sécurité, et
c'est précisément ce que cette campagne existe pour trouver.

- [ ] **Step 8 : commit**

```bash
git add src/common/errmsg.hpp src/pty/pty.cpp \
        src/common/oom.hpp src/common/oom.cpp \
        src/apps/browser/spawn.hpp src/apps/browser/spawn.cpp \
        tests/test_browser_spawn.cpp
git commit -m "feat(navigateur): lancer le moteur dans son propre processus, borne et sacrifiable"
```

---

# Tâche 3 — LA TRANCHE VERTICALE : tout tourne

**C'est la tâche qui décide de la santé du chantier.** À sa fin, l'entrée du catalogue, le
`fork`/`execve`, le socketpair, les **deux** `std::visit`, l'`OutQueue`, la récolte et la
peinture existent **et tournent**. Chaque module des jalons suivants atterrira dans un
chemin d'appel déjà vivant, et son branchement sera le changement d'une ligne — ce
changement d'une ligne *étant* la preuve de l'appelant.

Le moteur de cette tâche est un **bouchon** : il peint une grille fixe, affiche l'URL qu'on
lui donne et renvoie les frappes en écho. Aucun réseau, aucun HTML, aucun JS.

**Pourquoi le crédit n'est PAS dans cette tâche.** Le bouchon est **piloté par les
évènements** : il ne compose que lorsqu'il reçoit un message, donc son débit est borné par
la vitesse de frappe de l'utilisateur. Il ne peut structurellement pas noyer le démon. Le
crédit devient nécessaire à la tâche 4, quand un moteur qui se repeint **tout seul** arrive
— et la tâche 4 s'ouvre justement par le test qui échoue sans lui.

**Files:**
- Create: `src/web/renderer/renderer.hpp`, `src/web/renderer/renderer.cpp`
- Create: `src/apps/browser/browser.hpp`, `src/apps/browser/browser.cpp`
- Modify: `src/app/catalog.cpp`
- Modify: `src/main.cpp`
- Test: `tests/test_browser.cpp`, `tests/test_web_renderer.cpp`

**Interfaces:**
- Consumes: tout `sshos::web::` (tâche 1), `sshos::spawn_engine` / `EngineProc` (tâche 2),
  `sshos::App` / `Host` (`app/app.hpp`), `sshos::OutQueue`, `sshos::View`,
  `sshos::daemon_exe_path()` (`daemon/daemonize.hpp`).
- Produces:
  - `int sshos::web::run_renderer(int sock_fd);`
  - `class sshos::WebApp : public App;` — construite par
    `explicit WebApp(std::function<EngineProc()> launcher = {})`, le lanceur vide voulant
    dire « le vrai ».
  - `std::unique_ptr<App> sshos::make_browser();`

---

- [ ] **Step 1 : écrire les tests de l'`App`, et voir le rouge**

Créer `tests/test_browser.cpp`. **Aucun de ces cas ne forke** : le lanceur injecté rend un
bout de `socketpair` que le test garde en main. C'est ce qui permet de piloter le protocole
des deux côtés sans un seul processus.

```cpp
#include "apps/browser/browser.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <string>

#include "harness.hpp"
#include "render/surface.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;

namespace {

struct FakeHost : Host {
  std::string title;
  int invalidations = 0;
  uint64_t next_token = 1;
  std::vector<pid_t> children;
  std::vector<uint64_t> unwatched;
  int close_requests = 0;

  void set_title(std::string t) override { title = std::move(t); }
  void request_close() override { ++close_requests; }
  void invalidate() override { ++invalidations; }
  uint64_t watch(int, uint32_t) override { return next_token++; }
  void unwatch(uint64_t t) override { unwatched.push_back(t); }
  void watch_child(pid_t p) override { children.push_back(p); }
};

// Le bout du tuyau que le TEST tient. Le WebApp recoit l'autre.
struct FauxMoteur {
  Fd nous;

  std::function<EngineProc()> lanceur() {
    return [this] {
      int sv[2] = {-1, -1};
      if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) != 0) return EngineProc{};
      nous.reset(sv[0]);
      EngineProc p;
      p.pid = 0;   // aucun processus : rien a recolter, rien a surveiller
      p.sock.reset(sv[1]);
      return p;
    };
  }

  // Tout ce que l'App nous a envoye, decode.
  std::vector<web::ToEngine> recu() {
    std::vector<web::ToEngine> out;
    web::ToEngineDecoder d;
    char buf[64 * 1024];
    ::fcntl(nous.get(), F_SETFL, O_NONBLOCK);
    for (;;) {
      const ssize_t n = ::read(nous.get(), buf, sizeof buf);
      if (n <= 0) break;
      d.feed(std::string_view(buf, static_cast<size_t>(n)));
    }
    while (const auto m = d.next()) out.push_back(*m);
    return out;
  }

  void envoyer(const web::FromEngine& m) {
    const std::string s = web::encode(m);
    size_t off = 0;
    while (off < s.size()) {
      const ssize_t n = ::write(nous.get(), s.data() + off, s.size() - off);
      if (n <= 0) return;
      off += static_cast<size_t>(n);
    }
  }
};

template <class T>
int count_of(const std::vector<web::ToEngine>& v) {
  int n = 0;
  for (const auto& m : v) {
    if (std::get_if<T>(&m) != nullptr) ++n;
  }
  return n;
}

web::Grid grid_saying(uint16_t cols, uint16_t rows, uint16_t y, std::string_view row_text) {
  web::Grid g;
  g.tab = 0;
  g.seq = 1;
  g.cols = cols;
  g.rows = rows;
  web::WireRow r;
  r.y = y;
  for (char c : row_text) {
    r.runs.push_back(web::WireRun{static_cast<char32_t>(c), Color::def(), Color::def(), 0, 1});
  }
  g.rows_data.push_back(std::move(r));
  return g;
}

}  // namespace

TEST(browser_opens_a_tab_and_announces_its_viewport_on_attach) {
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{100, 36});

  const auto vus = m.recu();
  CHECK_EQ(count_of<web::Open>(vus), 1);
  CHECK(count_of<web::Viewport>(vus) >= 1);
  CHECK_EQ(host.title, std::string("Navigateur"));

  // LE VIEWPORT ANNONCE EST CELUI DE LA ZONE DE CONTENU, PAS DE LA FENETRE.
  // Le chrome appartient a l'App (§6.5) : une page qui croirait disposer des
  // 36 rangees peindrait sous la ligne d'etat, et le decalage ne se
  // rattraperait jamais.
  for (const auto& msg : vus) {
    if (const auto* v = std::get_if<web::Viewport>(&msg)) {
      CHECK(v->rows < 36);
      CHECK_EQ(v->cols, 100);
    }
  }
}

TEST(browser_forwards_a_keystroke_to_the_engine) {
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.recu();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'z';
  app.on_key(k);

  const auto vus = m.recu();
  REQUIRE_EQ(count_of<web::KeyIn>(vus), 1);
}

TEST(browser_input_sequence_numbers_strictly_increase) {
  // `in_seq` EST LE SEUL MOYEN de distinguer « le moteur travaille » -- ce qui
  // est son droit -- de « le moteur ne repond plus aux gestes », qui ne l'est
  // pas. Un compteur qui ne bouge pas rend la bande d'attente (tache 11)
  // impossible a declencher.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{80, 24});
  (void)m.recu();

  KeyEvent k;
  k.key = Key::Char;
  k.ch = U'a';
  app.on_key(k);
  app.on_key(k);
  app.on_key(k);

  const auto vus = m.recu();
  uint32_t precedent = 0;
  int vus_key = 0;
  for (const auto& msg : vus) {
    if (const auto* ki = std::get_if<web::KeyIn>(&msg)) {
      CHECK(ki->in_seq > precedent);
      precedent = ki->in_seq;
      ++vus_key;
    }
  }
  CHECK_EQ(vus_key, 3);
}

TEST(browser_paints_the_grid_it_received) {
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  m.envoyer(web::FromEngine{grid_saying(40, 8, 0, "bonjour le monde")});
  CHECK_EQ(app.on_io(1, EPOLLIN) == IoStatus::Ok, true);

  Surface s(40, 10);
  app.render(s.root());

  // LA LIGNE 0 EST LE CHROME, pas la page : la grille commence en dessous.
  bool trouve = false;
  for (int y = 0; y < 10; ++y) {
    if (s.text_row(y).find("bonjour le monde") != std::string::npos) {
      CHECK(y >= 1);
      trouve = true;
    }
  }
  CHECK(trouve);
}

TEST(browser_never_lets_a_page_paint_over_the_chrome) {
  // STRUCTURELLEMENT IMPOSSIBLE, et c'est le point du §6.5 : le blit se fait
  // dans v.sub(content_rect), donc une grille plus haute que la zone de
  // contenu est CLIPPEE, pas debordante. Une page hostile ne peut pas
  // repeindre la barre d'URL pour maquiller son adresse.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  // Une grille qui pretend faire 10 rangees de haut alors que la zone de
  // contenu en fait moins, et qui ecrit sur toutes.
  web::Grid g;
  g.tab = 0; g.seq = 1; g.cols = 40; g.rows = 10;
  for (uint16_t y = 0; y < 10; ++y) {
    web::WireRow r;
    r.y = y;
    r.runs.push_back(web::WireRun{U'X', Color::def(), Color::def(), 0, 40});
    g.rows_data.push_back(std::move(r));
  }
  m.envoyer(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);

  Surface s(40, 10);
  app.render(s.root());
  CHECK(s.text_row(0).find("XXXX") == std::string::npos);
}

TEST(browser_closes_the_source_when_the_engine_hangs_up) {
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  m.nous.reset();  // le moteur ferme son bout
  CHECK(app.on_io(1, EPOLLIN | EPOLLHUP) == IoStatus::Closed);
}

TEST(browser_stops_asking_for_wakeups_even_when_the_credit_cannot_be_sent) {
  // LA BOUCLE ACTIVE, ET CE QUI LA DECLENCHERAIT. refresh_delay_ms() prend le
  // MINIMUM sur toutes les fenetres : un ack_due_ qui ne retombe pas fait
  // tourner le demon ENTIER a un reveil par milliseconde. Ici le moteur est
  // mort avant qu'on rende la main, donc l'envoi ne peut pas aboutir -- et
  // refresh_ms() doit RETOMBER A -1 quand meme.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 3;
  m.envoyer(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);
  Surface s(40, 10);
  app.render(s.root());
  REQUIRE_EQ(app.refresh_ms(), 1);

  m.nous.reset();     // le moteur disparait, l'envoi ne peut plus aboutir
  app.on_refresh();
  CHECK_EQ(app.refresh_ms(), -1);
}

TEST(browser_does_not_ask_the_daemon_to_wake_it_when_nothing_is_pending) {
  // AU REPOS, refresh_ms() DOIT RENDRE -1. Le fond d'ecran du bureau se
  // rafraichit deja une fois par seconde ; un navigateur qui demanderait un
  // reveil periodique pour rien ferait tourner le demon a vide, et le
  // critere 6 du §14.5 le mesure a la sonde.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  CHECK_EQ(app.refresh_ms(), -1);
}
```

Run: `cmake --build build-release -j"$(nproc)" 2>&1 | tail -5`
Expected: **FAIL** — `fatal error: apps/browser/browser.hpp: No such file or directory`.

- [ ] **Step 2 : écrire `src/web/renderer/renderer.hpp`**

```cpp
#pragma once

namespace sshos::web {

// LE POINT D'ENTREE DU PROCESSUS MOTEUR.
//
// C'est une FONCTION de sshos_core, pas du code dans main.cpp, et la raison
// n'est pas cosmetique : CMakeLists retire main.cpp de la bibliotheque, donc
// rien de ce qui s'y trouve n'est atteignable par la suite de tests. DEUX
// defauts de redemarrage se sont deja caches exactement la (le budget
// d'attente d'une seconde, puis le compteur de redemarrages). Tout ce qui
// decide quelque chose doit vivre ailleurs. main.cpp n'a donc qu'une ligne :
// l'appel.
//
// `sock_fd` est le descripteur 3, pose par spawn_engine(). Rend le code de
// sortie du processus : 0 quand le demon a ferme proprement, non nul sinon.
int run_renderer(int sock_fd);

// ⚠️ `web_journal_path()` N'EST PAS DECLAREE ICI : elle appartient a la
// tache 5, avec le journal qu'elle sert. La declarer des maintenant en
// ferait une orpheline -- un candidat de plus au balayage -- pour rien.
// C'est la doctrine du projet appliquee a la lettre : on ecrit l'aiguillage
// quand son appelant arrive.

// L'ETAT D'UN ONGLET, version bouchon. Il n'y a encore ni document, ni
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
};

// LE MOTEUR, ET IL EST PUR : ni descripteur, ni horloge, ni processus.
//
// C'est la meme decision que pour vt::Screen, et pour la meme raison : une
// machine a etats sans entrees/sorties se pilote octet par octet depuis un
// test, se fuzze sans forker, et se rejoue depuis une seule graine. La boucle
// d'entrees/sorties, elle, tient en vingt lignes et ne decide de RIEN -- ce
// qui est exactement ce qu'on veut du seul endroit qu'aucun test unitaire ne
// peut atteindre.
class RendererCore {
 public:
  // Avale les octets venus du demon, rend ceux a lui renvoyer.
  [[nodiscard]] std::string feed(std::string_view bytes);

  // Le demon nous parle un protocole que nous ne connaissons pas. Definitif.
  [[nodiscard]] bool failed() const { return dec_.failed(); }

  const std::map<TabId, TabState>& tabs_for_tests() const { return tabs_; }

 private:
  ToEngineDecoder dec_;
  std::map<TabId, TabState> tabs_;
};

}  // namespace sshos::web
```

⚠️ **`renderer.hpp` inclut donc `<map>`, `<string>`, `<string_view>` et
`web/wire/wire.hpp`.** C'est le seul en-tête de `src/web/` que `main.cpp` verra.

- [ ] **Step 3 : écrire `src/web/renderer/renderer.cpp` (le bouchon)**

```cpp
#include "web/renderer/renderer.hpp"

#include <unistd.h>

#include <cerrno>
#include <map>
#include <string>
#include <string_view>

#include "common/overloaded.hpp"
#include "render/width.hpp"
#include "web/wire/wire.hpp"

namespace sshos::web {
namespace {

// Assemble une rangee en FUSIONNANT les plages identiques. Une plage par
// cellule serait correcte et couterait 18 octets par colonne ; ce format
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

// Ecrit `row_text` (ASCII) a partir de la colonne 0, puis complete la rangee
// avec des espaces jusqu'a `cols`. LA RANGEE EST TOUJOURS PLEINE : une
// grille complete est ce que le §6.3 transporte, et une rangee courte
// laisserait a l'App le soin de deviner ce qu'il y a derriere.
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

Grid compose(TabId tab, TabState& st) {
  Grid g;
  g.tab = tab;
  g.cols = st.cols;
  g.rows = st.rows;
  g.seq = ++st.seq;
  if (st.cols == 0 || st.rows == 0) return g;

  // Une bande inversee en tete : elle prouve a l'oeil nu que ce qu'on voit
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

}  // namespace

std::string RendererCore::feed(std::string_view bytes) {
  dec_.feed(bytes);

  while (const auto msg = dec_.next()) {
    // std::visit EXHAUSTIF, DANS LES DEUX PROCESSUS. Ajouter un message sans
    // le traiter ici ne compile pas. Ne JAMAIS y mettre de `default` ni de
    // surcharge `auto&&` : c'est la porte d'entree du moteur, et le silence a
    // une porte d'entree est ce qui a coute vingt-quatre defauts a ce projet.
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
                   // Le credit arrive a la tache 4. Le recevoir sans rien en
                   // faire est correct AUJOURD'HUI -- le bouchon ne compose
                   // que sur evenement -- et ce sera le changement d'une ligne
                   // demain. C'est le motif du §14.1 : on ecrit l'aiguillage
                   // d'abord, l'implementation ensuite, et ce changement d'une
                   // ligne EST la preuve de l'appelant.
                   [&](const Credit&) {},
                   [&](const Stop&) {},
               },
               *msg);
  }

  if (dec_.failed()) return {};

  std::string sortie;
  for (auto& [tab, st] : tabs_) {
    if (!st.dirty) continue;
    st.dirty = false;
    sortie += encode(FromEngine{compose(tab, st)});
    sortie += encode(FromEngine{Status{tab, st.in_seq, "Navigateur", st.url}});
  }
  return sortie;
}

// LA BOUCLE, ET ELLE NE DECIDE DE RIEN. C'est le seul code de ce fichier
// qu'aucun test unitaire ne peut atteindre : il ne doit donc contenir aucune
// regle, aucun seuil, aucun compte. Tout cela vit dans RendererCore.
int run_renderer(int sock_fd) {
  RendererCore core;
  char buf[64 * 1024];

  for (;;) {
    const ssize_t n = ::read(sock_fd, buf, sizeof buf);
    if (n == 0) return 0;  // le demon a ferme : sortie propre
    if (n < 0) {
      if (errno == EINTR) continue;
      return 1;
    }
    const std::string sortie = core.feed(std::string_view(buf, static_cast<size_t>(n)));
    if (core.failed()) return 2;  // le demon nous parle un protocole inconnu
    if (!sortie.empty() && !write_all(sock_fd, sortie)) return 1;
  }
}

}  // namespace sshos::web
```

- [ ] **Step 4 : écrire `src/apps/browser/browser.hpp`**

```cpp
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "app/app.hpp"
#include "apps/browser/spawn.hpp"
#include "common/outqueue.hpp"
#include "web/wire/wire.hpp"

namespace sshos {

// L'APPLICATION MINCE. Elle envoie des URL et des entrees, elle recoit une
// grille de cellules, et elle possede le chrome.
//
// LE CHROME LUI APPARTIENT, ET C'EST LA DECISION QUI COMPTE (§6.5) : barre
// d'URL, ligne d'etat, bande d'erreur doivent rester vivantes et CLIQUABLES
// quand le moteur est mort ou bloque. Un bouton « Recharger » dessine par le
// processus qu'il doit relancer ne sert a rien. Le fil ne transporte que la
// zone de contenu, et une page ne peut donc STRUCTURELLEMENT pas peindre
// par-dessus le chrome : le blit se fait dans v.sub(content_rect).
class WebApp : public App {
 public:
  // LE LANCEUR EST TOUJOURS INJECTE, sans valeur par defaut, et ce n'est pas
  // du purisme : le chemin du binaire vient de daemon_exe_path(), qui vit
  // dans daemon/. Or AUCUNE application de ce projet n'inclut daemon/ --
  // verifie : apps/ inclut apps, vt, render, common, app, pty et input, et
  // rien d'autre. C'est donc le CATALOGUE qui fournit le lanceur reel, lui
  // qui porte deja la seule entorse deliberee a la regle de dependance et qui
  // le dit en toutes lettres dans son propre commentaire.
  //
  // Effet de bord heureux : il n'existe plus de branche « lanceur absent »,
  // donc plus de branche qu'aucun test ne couvre.
  explicit WebApp(std::function<EngineProc()> launcher);
  ~WebApp() override;

  void attach(Host& host) override;
  void render(View v) override;
  void on_key(const KeyEvent& k) override;
  void on_mouse(const MouseEvent& m) override;
  void on_resize(Size s) override;
  IoStatus on_io(uint64_t token, uint32_t events) override;
  void on_child_exit(int status) override;
  int refresh_ms() const override;

  Size min_size() const override { return {24, 6}; }

 private:
  void start_engine();
  void send(const web::ToEngine& m);
  void pump_out();
  void rearm(bool want_write);
  void drop_source();   // retire le descripteur de l'epoll -- voir sa definition
  void draw_chrome(View v);

  // UNE SEULE DEFINITION DE LA GEOMETRIE, et elle prend une Size, pas une
  // View : render(), on_resize() et on_mouse() en ont besoin, et seul le
  // premier a une View sous la main. Deux calculs de la meme geometrie sont
  // exactement la faute qui a rendu un bouton de Modal incliquable le 20 aout
  // 2026 -- draw() et hit() doivent lire LE MEME rectangle.
  Rect content_rect(Size s) const;

  std::function<EngineProc()> launcher_;
  Host* host_ = nullptr;
  EngineProc engine_;
  uint64_t token_ = 0;
  bool watching_write_ = false;

  web::FromEngineDecoder dec_;
  OutQueue out_;

  web::Grid grid_;
  bool have_grid_ = false;
  std::string url_ = "file:///etc/os-release";
  std::string title_;
  uint32_t in_seq_ = 0;
  uint32_t echoed_in_seq_ = 0;
  Size size_{80, 24};
  std::string error_;   // vide tant que le moteur vit
};

}  // namespace sshos
```

- [ ] **Step 5 : écrire `src/apps/browser/browser.cpp`**

```cpp
#include "apps/browser/browser.hpp"

#include <sys/epoll.h>
#include <unistd.h>

#include <cerrno>
#include <utility>

#include "common/overloaded.hpp"
#include "render/width.hpp"

namespace sshos {
namespace {

// L'ONGLET UNIQUE DU J1. Les onglets multiples arrivent au J7 ; le champ
// existe des maintenant parce que le protocole le porte, et parce qu'un
// identifiant ajoute apres coup se retrouve toujours a valoir zero quelque
// part.
constexpr web::TabId kTab = 0;

// Le plafond de CE QU'ON ENVOIE au moteur. Ce sens-la ne transporte que des
// messages de controle, bornes par la vitesse de frappe : s'il deborde, ce
// n'est pas de la contre-pression, c'est un moteur qui ne lit plus.
constexpr size_t kEngineOutCeiling = 256u * 1024u;

// Un reveil, juste assez tot pour emettre le credit du tour precedent, et
// JAMAIS de reveil au repos.
constexpr int kCreditWakeMs = 1;

}  // namespace

WebApp::WebApp(std::function<EngineProc()> launcher)
    : launcher_(std::move(launcher)), out_(kEngineOutCeiling) {}

WebApp::~WebApp() {
  // Le moteur meurt avec sa fenetre. SIGKILL AU GROUPE : setsid() a ete
  // appele dans l'enfant precisement pour que ce geste-ci atteigne tout ce
  // que le moteur a pu engendrer, et rien d'autre.
  if (engine_.pid > 0) ::kill(-engine_.pid, SIGKILL);
}

void WebApp::start_engine() {
  engine_ = launcher_();
  if (!engine_.ok()) {
    error_ = engine_.error.empty() ? "le moteur n'a pas demarre" : engine_.error;
    return;
  }
  set_nonblock(engine_.sock.get());
  token_ = host_->watch(engine_.sock.get(), EPOLLIN);
  // On ne surveille un enfant que s'il en existe un : le lanceur des tests
  // rend un socketpair sans processus derriere.
  if (engine_.pid > 0) host_->watch_child(engine_.pid);
}

void WebApp::attach(Host& host) {
  host_ = &host;
  host_->set_title("Navigateur");
  start_engine();
  if (error_.empty()) {
    send(web::ToEngine{web::Open{kTab}});
    send(web::ToEngine{web::Navigate{kTab, url_}});
  }
  // AUCUN Viewport ICI, et c'est verifie dans le code du demon, pas suppose :
  // Session::render() appelle on_resize() juste avant le premier render() de
  // toute fenetre neuve, parce que `sent_size` naît a {0,0} et ne peut donc
  // pas egaler la taille cliente reelle (session.cpp, la boucle de
  // composition). Le viewport part donc de la, avec la VRAIE taille.
  //
  // En annoncer un ici obligerait a inventer une taille -- 80x24 par defaut --
  // que le moteur mettrait en page pour rien avant d'etre corrige une trame
  // plus tard. Une taille inventee sur le fil est un mensonge, meme
  // supersede.
}

void WebApp::send(const web::ToEngine& m) {
  if (!engine_.sock.valid()) return;
  out_.push(web::encode(m));
  pump_out();
}

void WebApp::pump_out() {
  if (!engine_.sock.valid()) return;
  // UN DEBORDEMENT ICI N'EST PAS DE LA CONTRE-PRESSION. Ce sens ne porte que
  // du controle : s'il s'accumule, c'est que le moteur ne lit plus. On le
  // traite comme une mort, ce qu'il est fonctionnellement.
  if (out_.take_overflow() != OutQueue::Overflow::None) {
    error_ = "le moteur ne lit plus";
    // ET ON RETIRE LA SOURCE, comme les trois autres chemins de mort. Ce
    // commentaire dit deux lignes plus haut qu'on traite ce cas comme une
    // mort : ne pas debrancher ici serait un commentaire qui contredit son
    // propre code, et surtout un socket de moteur sourd laisse dans un epoll
    // DE NIVEAU. La ronde 2 de la tache 3 a trouve exactement ce trou.
    drop_source();
    return;
  }
  out_.flush(engine_.sock.get());
  rearm(out_.wants_write());
}

void WebApp::rearm(bool want_write) {
  // JAMAIS D'EPOLLOUT PERMANENT. Il est de niveau, donc toujours pret : le
  // laisser arme ferait tourner le demon a vide, ce que le critere 6 du
  // §14.5 mesure a la sonde. On ne l'arme que tant qu'il reste a ecrire.
  if (want_write == watching_write_) return;
  if (token_ != 0) host_->unwatch(token_);
  token_ = host_->watch(engine_.sock.get(),
                        want_write ? (EPOLLIN | EPOLLOUT) : EPOLLIN);
  watching_write_ = want_write;
}

Rect WebApp::content_rect(Size s) const {
  // Rangee 0 : la barre d'URL. Derniere rangee : la ligne d'etat. Une rangee
  // de plus pour la bande quand le moteur est mort (tache 5).
  const int haut = 1;
  const int bas = error_.empty() ? 1 : 2;
  const int h = s.h - haut - bas;
  return Rect{0, haut, s.w > 0 ? s.w : 0, h > 0 ? h : 0};
}

void WebApp::on_resize(Size s) {
  size_ = s;
  const Rect c = content_rect(s);
  send(web::ToEngine{web::Viewport{kTab, static_cast<uint16_t>(c.w),
                                   static_cast<uint16_t>(c.h)}});
}

void WebApp::on_key(const KeyEvent& k) {
  ++in_seq_;
  send(web::ToEngine{web::KeyIn{kTab, in_seq_, static_cast<uint16_t>(k.key),
                                k.ch, k.mods}});
}

void WebApp::on_mouse(const MouseEvent& m) {
  const Rect c = content_rect(size_);
  if (!c.contains(m.x, m.y)) return;   // le chrome sera servi a la tache 10
  ++in_seq_;
  send(web::ToEngine{web::MouseIn{kTab, in_seq_, static_cast<uint8_t>(m.action),
                                  m.button, static_cast<uint16_t>(m.x),
                                  static_cast<uint16_t>(m.y - c.y), m.mods}});
}

IoStatus WebApp::on_io(uint64_t token, uint32_t events) {
  if (token != token_) return IoStatus::Ok;

  if ((events & EPOLLOUT) != 0) pump_out();

  if ((events & EPOLLIN) != 0) {
    char buf[64 * 1024];
    for (;;) {
      const ssize_t n = ::read(engine_.sock.get(), buf, sizeof buf);
      if (n > 0) {
        dec_.feed(std::string_view(buf, static_cast<size_t>(n)));
        continue;
      }
      if (n == 0) { events |= EPOLLHUP; break; }
      if (errno == EINTR) continue;
      break;   // EAGAIN : plus rien a lire pour ce tour
    }

    while (const auto msg = dec_.next()) {
      std::visit(overloaded{
                     [&](const web::Grid& g) {
                       grid_ = g;
                       have_grid_ = true;
                     },
                     [&](const web::Status& s) {
                       title_ = s.title;
                       url_ = s.url;
                       echoed_in_seq_ = s.in_seq;
                     },
                 },
                 *msg);
      host_->invalidate();
    }

    if (dec_.failed()) {
      // MOTEUR FELON. Un tag inconnu compris : ce processus n'est pas celui
      // qu'on a lance, ou il a ete detourne. SIGKILL au groupe, pas de
      // question.
      if (engine_.pid > 0) ::kill(-engine_.pid, SIGKILL);
      error_ = "le moteur a envoye n'importe quoi";
      drop_source();
      host_->invalidate();
      return IoStatus::Closed;
    }
  }

  if ((events & (EPOLLHUP | EPOLLERR)) != 0) {
    // Traitement IDEMPOTENT : on_child_exit et l'EOF arrivent dans un ordre
    // NON GARANTI (§7). Celui qui passe en premier pose le message ; le
    // second ne doit rien defaire.
    if (error_.empty()) error_ = "le moteur s'est arrete";
    drop_source();
    host_->invalidate();
    return IoStatus::Closed;
  }

  return IoStatus::Ok;
}

void WebApp::on_child_exit(int) {
  if (error_.empty()) error_ = "le moteur s'est arrete";
  drop_source();
  if (host_ != nullptr) host_->invalidate();
}

// RETIRER LE DESCRIPTEUR DE L'EPOLL, ET C'EST UN DEFAUT *CRITIQUE* QUAND ON
// L'OUBLIE. Rendre IoStatus::Closed ne retire RIEN : le chemin generique du
// demon (Session::on_fd_event) delegue ce geste a l'application, et le
// commentaire d'app.hpp -- « l'hote retire la surveillance » -- decrit une
// promesse que personne n'implemente.
//
// Or l'epoll de ce demon est de NIVEAU, et EPOLLHUP est signale QUEL QUE SOIT
// le masque demande. Un socket de moteur mort qui reste enregistre fait donc
// tourner le demon a 100 % d'un coeur, en silence, TANT QUE LA FENETRE RESTE
// OUVERTE -- et cette fenetre est justement faite pour survivre a la mort du
// moteur, pour porter sa bande [Recharger]. Le demon documente ce danger
// exact en face de son propre socket client (daemon.cpp), ou il appelle
// drop_client() pour cette seule raison.
//
// `HostImpl::unwatch` tolere explicitement un jeton inconnu -- son
// commentaire prevoit « une application qui se debranche deux fois, une fois
// sur EPOLLHUP, une fois dans son destructeur » -- donc appeler ceci depuis
// les trois chemins de mort est sur par construction.
void WebApp::drop_source() {
  if (token_ == 0 || host_ == nullptr) return;
  host_->unwatch(token_);
  token_ = 0;
  watching_write_ = false;
}

int WebApp::refresh_ms() const {
  // -1 AU REPOS, et c'est un critere de fin du jalon. Le seul reveil que ce
  // navigateur demande est celui qui lui sert a rendre son credit (tache 4).
  return -1;
}

void WebApp::draw_chrome(View v) {
  const Style barre{Color::def(), Color::def(), attr::Reverse};
  v.fill(Rect{0, 0, v.w(), 1}, barre);
  v.text(1, 0, url_, barre);

  const int y = v.h() - 1;
  if (y > 0) {
    const Style etat{Color::def(), Color::def(), attr::Dim};
    v.fill(Rect{0, y, v.w(), 1}, etat);
    v.text(1, y, error_.empty() ? title_ : error_, etat);
  }
}

void WebApp::render(View v) {
  draw_chrome(v);
  if (!have_grid_) return;

  const Rect c = content_rect(Size{v.w(), v.h()});
  if (c.h <= 0 || c.w <= 0) return;
  View page = v.sub(c);

  for (const web::WireRow& row : grid_.rows_data) {
    int x = 0;
    for (const web::WireRun& run : row.runs) {
      const Style st{run.fg, run.bg, run.attrs};
      for (uint16_t k = 0; k < run.count; ++k) {
        page.put(x, row.y, run.ch, st);
        x += char_width(run.ch);
      }
    }
  }
}

}  // namespace sshos
```

⚠️ **Une seule fonction calcule la géométrie de la zone de contenu, et les trois appelants
la relisent.** `render()`, `on_resize()` et `on_mouse()` passent tous par `content_rect()`.
Ce n'est pas du rangement : deux calculs de la même géométrie sont **exactement** la faute
qui a rendu un bouton de `Modal` peint sur le bureau et incliquable le 20 août 2026, et
qu'on retrouvera à la tâche 5 (`ErrorBand`) puis à la tâche 10 (`UrlBar`). La règle du
projet est `layout()` une fois, `draw()` et `hit()` relisent — ici, `content_rect()` une
fois, et personne d'autre ne pose de rectangle.

⚠️ **`attach()` annonce le viewport initial en appelant `on_resize(size_)`**, pas en
recopiant son calcul. Une seconde voie vers le même message serait la même faute, une porte
plus loin.

- [ ] **Step 5 bis : les tests du cœur du moteur, sans un seul processus**

Créer `tests/test_web_renderer.cpp`. `RendererCore` étant pure, tout se pilote octet par
octet — c'est exactement ce que `vt::Screen` permet, et pour la même raison.

```cpp
#include "web/renderer/renderer.hpp"

#include <string>

#include "harness.hpp"
#include "web/wire/wire.hpp"

using namespace sshos;
using namespace sshos::web;

namespace {

// Rejoue la sortie du moteur en messages, comme le ferait le demon.
std::vector<FromEngine> decode_back(const std::string& octets) {
  FromEngineDecoder d;
  d.feed(octets);
  std::vector<FromEngine> out;
  while (const auto m = d.next()) out.push_back(*m);
  return out;
}

const Grid* first_grid(const std::vector<FromEngine>& v) {
  for (const auto& m : v) {
    if (const Grid* g = std::get_if<Grid>(&m)) return g;
  }
  return nullptr;
}

// Le texte d'une rangee de la grille, plages developpees.
std::string row_text(const Grid& g, uint16_t y) {
  std::string out;
  for (const WireRow& row : g.rows_data) {
    if (row.y != y) continue;
    for (const WireRun& run : row.runs) {
      for (uint16_t k = 0; k < run.count; ++k) {
        out += (run.ch < 0x80) ? static_cast<char>(run.ch) : '?';
      }
    }
  }
  return out;
}

std::string request_bytes(std::initializer_list<ToEngine> msgs) {
  std::string fil;
  for (const ToEngine& m : msgs) fil += encode(m);
  return fil;
}

}  // namespace

TEST(web_renderer_says_nothing_until_it_has_a_viewport) {
  // UNE GRILLE DE ZERO PAR ZERO N'EST PAS UNE GRILLE. Emettre avant de savoir
  // la taille ferait peindre a l'App une page qui n'a jamais existe.
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({ToEngine{Open{0}}}));
  CHECK(decode_back(sortie).empty());
  CHECK(!core.failed());
}

TEST(web_renderer_paints_the_url_it_was_given) {
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}},
      ToEngine{Viewport{0, 60, 20}},
      ToEngine{Navigate{0, "file:///etc/os-release"}},
  }));
  const auto msgs = decode_back(sortie);
  const Grid* g = first_grid(msgs);
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 1).find("file:///etc/os-release") != std::string::npos);
}

TEST(web_renderer_echoes_the_keystrokes_it_receives) {
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const std::string sortie = core.feed(request_bytes({
      ToEngine{KeyIn{0, 1, 2, U'o', 0}},
      ToEngine{KeyIn{0, 2, 2, U'k', 0}},
  }));
  const Grid* g = first_grid(decode_back(sortie));
  REQUIRE(g != nullptr);
  CHECK(row_text(*g, 3).find("frappes : ok") != std::string::npos);
}

TEST(web_renderer_echoes_the_input_sequence_back_in_its_status) {
  // L'ECHO DE `in_seq` EST LE SEUL DISCRIMINANT entre « le moteur travaille »
  // -- son droit -- et « le moteur ne repond plus aux gestes ». Sans lui, la
  // bande d'attente de la tache 11 n'a aucun moyen de se declencher, et une
  // absence de trame pendant dix secondes serait indiscernable d'un blocage.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 60, 20}}}));
  const std::string sortie = core.feed(request_bytes({ToEngine{KeyIn{0, 77, 2, U'a', 0}}}));
  bool vu = false;
  for (const auto& m : decode_back(sortie)) {
    if (const Status* st = std::get_if<Status>(&m)) {
      CHECK_EQ(st->in_seq, 77u);
      vu = true;
    }
  }
  CHECK(vu);
}

TEST(web_renderer_sequence_numbers_never_repeat) {
  // Le credit (tache 4) acquitte PAR NUMERO. Deux grilles portant le meme
  // numero rendraient l'acquittement ambigu, et le moteur pourrait rester
  // bloque sur un credit deja consomme.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  uint32_t precedent = 0;
  for (int i = 0; i < 5; ++i) {
    const std::string sortie =
        core.feed(request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'x', 0}}}));
    const Grid* g = first_grid(decode_back(sortie));
    REQUIRE(g != nullptr);
    CHECK(g->seq > precedent);
    precedent = g->seq;
  }
}

TEST(web_renderer_emits_full_rows_so_the_app_never_guesses) {
  // UNE GRILLE COMPLETE, pas une rangee courte. Le §6.3 transporte une grille
  // pleine precisement pour qu'aucun etat ne soit a garder synchronise des
  // deux cotes d'une frontiere faillible.
  RendererCore core;
  const std::string sortie = core.feed(request_bytes({
      ToEngine{Open{0}}, ToEngine{Viewport{0, 37, 12}}, ToEngine{Navigate{0, "x"}},
  }));
  const Grid* g = first_grid(decode_back(sortie));
  REQUIRE(g != nullptr);
  REQUIRE(!g->rows_data.empty());
  for (const WireRow& row : g->rows_data) {
    uint32_t largeur = 0;
    for (const WireRun& run : row.runs) largeur += run.count;
    CHECK_EQ(largeur, 37u);
  }
}

TEST(web_renderer_fails_on_a_message_it_does_not_know) {
  // LE DEMON AUSSI PEUT ETRE LE MAUVAIS PROCESSUS. La regle est symetrique :
  // le moteur est toujours le meme binaire que son demon, donc un tag inconnu
  // dans CE sens veut dire la meme chose que dans l'autre.
  RendererCore core;
  std::string faux;
  faux += static_cast<char>(0xEE);          // tag inconnu
  faux += std::string(4, '\0');             // longueur nulle
  (void)core.feed(faux);
  CHECK(core.failed());
}

TEST(web_renderer_forgets_a_closed_tab) {
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  REQUIRE_EQ(core.tabs_for_tests().size(), static_cast<size_t>(1));
  (void)core.feed(request_bytes({ToEngine{Close{0}}}));
  CHECK(core.tabs_for_tests().empty());
}
```

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_renderer`
Expected: **PASS**, 8 cas.

⚠️ Le cas `web_renderer_says_nothing_until_it_has_a_viewport` **échouera** contre la version
naïve de `compose()` qui émettrait une grille vide : c'est le premier rouge probant de cette
tâche. Le constater **avant** d'écrire le `if (st.cols == 0 || st.rows == 0) return g;`.

- [ ] **Step 6 : brancher le catalogue et `main.cpp`**

`src/app/catalog.cpp` — quatre lignes, pas une. (Le §14.4 de la spec dit « une ligne » ; il
compte l'entrée du tableau et oublie ses compagnes. Le fait, ici, c'est quatre.)

**Et c'est ici que le chemin du binaire est résolu, pas dans l'application.** Le catalogue
porte déjà **la seule entorse délibérée à la règle de dépendance du projet**, et son propre
commentaire le dit : *« ce fichier inclut les en-têtes de `apps/`, donc `app/` dépend ici de
`apps/` […] le catalogue est par définition la liste de ce qui existe »*. Lui faire porter
aussi `daemon_exe_path()` garde `apps/browser/` **entièrement libre de tout `daemon/`** —
ce qu'aucune application de ce projet n'inclut, vérifié.

```cpp
#include "apps/browser/browser.hpp"          // avec les trois autres, en tete
#include "apps/browser/spawn.hpp"
#include "daemon/daemonize.hpp"              // pour daemon_exe_path(), et pour lui seul
...
// PAR CHEMIN, PAS PAR INODE : apres une mise a jour, l'inode de ce processus
// est l'ancienne version. C'est la meme raison qui a sorti ce geste de
// main.cpp pour le client (voir daemon_exe_path).
std::unique_ptr<App> make_browser() {
  const std::string exe = daemon_exe_path();
  return std::make_unique<WebApp>([exe] { return spawn_engine(exe); });
}
...
      {"terminal", "Terminal", &make_terminal},
      {"fichiers", "Fichiers", &make_files},
      {"editeur", "Editeur", &make_editor},
      {"navigateur", "Navigateur", &make_browser},
```

⚠️ **`CatalogEntry::make` est un pointeur de fonction**, pas un `std::function` — son
commentaire dit pourquoi (« le catalogue est une table statique, il n'a rien à capturer »).
`make_browser` ci-dessus **ne capture rien non plus** : la lambda qu'elle *rend* capture,
mais elle-même reste une fonction libre. Ne pas transformer `CatalogEntry` pour ce jalon.

`src/main.cpp` — la branche, **en toute première instruction de `main()`**, avant même la
déclaration de `name` :

```cpp
int main(int argc, char** argv) {
  // LE MOTEUR WEB N'A QUE FAIRE DU SOCKET DU BUREAU, et cette branche est
  // AVANT le bloc current_socket_name() pour une raison mecanique :
  // read_boot_id() LEVE, et l'y soumettre donnerait au moteur un mode d'echec
  // sans aucun rapport avec son travail -- dans les environnements memes que
  // le §2 de REPRISE.md signale, c'est-a-dire un conteneur restreint.
  //
  // ABSENTE DE LA LIGNE `usage:` PLUS BAS, deliberement : ce n'est pas un
  // mode humain, c'est le nom que le demon se donne a lui-meme.
  if (argc > 1 && std::strcmp(argv[1], "--web-renderer") == 0) {
    return sshos::web::run_renderer(3);
  }

  std::string name;
  ...
```

avec `#include "web/renderer/renderer.hpp"` en tête.

- [ ] **Step 7 : constater le vert**

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests browser`
Expected: **PASS**, 7 cas.

Run: `./build-release/termos_tests`
Expected: `0 en echec, 0 assertions echouees`, zéro avertissement.

- [ ] **Step 8 : LE GESTE À LA MAIN — la première fois qu'on le voit**

C'est le moment que le §13 de la spec appelle « à dire avant, pas après ». **Le montrer.**

```bash
./build-release/termos
```

1. `Ctrl+A` puis `Espace` ouvre le menu ; taper `nav` ; `Entrée`.
2. Une fenêtre **Navigateur** s'ouvre. La bande inversée dit `moteur termos
   --web-renderer` : ce qu'on voit est peint par **l'autre processus**.
3. Taper quelques lettres : elles apparaissent en face de `frappes :`. **L'aller-retour
   complet vient de se faire.**
4. Redimensionner la fenêtre : la ligne `viewport :` change.
5. Dans un autre terminal :
   ```bash
   ps --ppid "$(~/.local/bin/termos --status | grep -o '[0-9]*')" -o pid,stat,cmd
   ```
   ⚠️ **Le LANCEUR, jamais le binaire nu** : `~/.local/libexec/termos --status` répond
   « aucun demon » alors que le bureau tourne (§9 de `REPRISE.md`).
6. Fermer la fenêtre, refaire le `ps` : le moteur a disparu, et **aucun `Z`**.

- [ ] **Step 9 : les deux vérifications mécaniques**

```bash
nm build-release/libsshos_core.a | grep _GLOBAL__sub_I_ | grep -i web   # vide
python3 tools/couches.py --strict                                       # 0
python3 tools/balayage.py --strict                                      # 0
```

- [ ] **Step 10 : campagne de mutation**

```bash
cp tools/mutation.py /var/tmp/camp_t3.py
# FILES = ["src/apps/browser/browser.cpp", "src/web/renderer/renderer.cpp"]
# FILTERS = ["browser", "web_renderer"]
DRY=1 python3 /var/tmp/camp_t3.py
python3 -u /var/tmp/camp_t3.py > /var/tmp/camp_t3.log
```

- [ ] **Step 11 : commit**

```bash
git add src/web/renderer src/apps/browser/browser.hpp src/apps/browser/browser.cpp \
        src/app/catalog.cpp src/main.cpp \
        tests/test_browser.cpp tests/test_web_renderer.cpp
git commit -m "feat(navigateur): la tranche verticale, du menu au moteur et retour"
```

---

# Tâche 4 — Le crédit d'une trame

**Le danger précis**, et il est écrit au §6.4 : le moteur repeint plus vite que le lien SSH
n'absorbe → l'`OutQueue` du **client** (plafond 1 Mo) déborde → l'utilisateur perd un
repaint (`Clean`) **ou toute sa session** (`Dirty` → fermeture). C'est la forme exacte du
seul gel silencieux et définitif que ce projet ait rencontré.

**Le mécanisme**, et il ne coûte ni minuterie neuve, ni réglage, ni mutex : le moteur ne
peut avoir qu'**un `Grid` non acquitté par onglet**, et le crédit n'est pas émis à la
réception mais **après que le démon a composé une trame le contenant**.

```
WebApp::on_io()    -> decode Grid{seq}, range, host_->invalidate()
WebApp::render(V)  -> blit ; pose ack_due_ = seq        (render n'ecrit RIEN)
WebApp::on_refresh() -> emet Credit{seq}, et rend refresh_ms() a -1
```

La cadence se cale alors automatiquement sur le plus lent des trois : le moteur, le
`FrameClock` à 33 ms, et le débit réel du lien.

⚠️ **Le piège du minimisé est réel, mais PAS pour la raison qu'annonce le §6.4 de la
spec** — et une bonne décision accrochée à un mauvais motif finit par être défaite.

Le §6.4 dit « `App::refresh_ms()` n'est honoré que pour les fenêtres visibles ». **C'est
faux, vérifié dans le code du démon** : `Session::refresh_delay_ms()` compte explicitement
les fenêtres minimisées, et son commentaire dit pourquoi — *« une application ne demande pas
d'horloge pour dessiner, elle la demande pour TRAVAILLER ; une copie de fichiers qui
s'arrête parce qu'on a réduit sa fenêtre serait un piège »*. La boucle qui appelle
`on_refresh()` ne les saute pas non plus.

**Le vrai mécanisme est ailleurs, et il mord quand même :** la boucle de composition
**saute les fenêtres minimisées** (`if (w.mode == WinMode::Minimized) continue;`), donc
`render()` n'est jamais appelée — et c'est `render()` qui pose `ack_due_`. Une fenêtre
réduite ne crédite donc rien, non parce qu'elle n'est pas réveillée, mais parce qu'elle
n'est **jamais peinte**.

La parade est inchangée et reste nécessaire : sans crédit, le moteur **compose quand même
et garde sa dernière grille**, qu'il émet dès le crédit reçu. Une trame n'est jamais perdue,
seulement **supersédée**.

> ⚠️ **CE QUE LA TÂCHE 3 A DÉJÀ POSÉ, ET POURQUOI CE N'EST PAS FINI.** Un test
> appartenant à cette tâche-ci s'était glissé dans le brief de la tâche 3 — mon erreur —
> et l'a donc forcée à livrer **la moitié daemon** du crédit : `WebApp` porte déjà
> `bool ack_due_`, `refresh_ms()` et `on_refresh()`, et `on_refresh()` efface le drapeau
> **avant** de tenter l'envoi. Côté moteur, la branche `Credit` est restée **vide**, ce qui
> est correct : le bouchon ne compose que sur évènement, donc rien ne peut le noyer.
>
> **Ce qui reste à faire ici, et ce n'est pas cosmétique :**
> 1. **Côté moteur** — tout : `credit`, `pending`, `last_sent`, et la branche `Credit` qui
>    cesse d'être vide.
> 2. **Côté démon — `ack_due_` doit passer de `bool` à `uint32_t`**, et c'est un vrai
>    défaut, pas un changement de type. Avec un booléen, `on_refresh()` envoie
>    `Credit{kTab, grid_.seq}` — **la séquence COURANTE, pas celle qui a été peinte**. Une
>    grille qui arrive entre le `render()` qui a posé le drapeau et le `on_refresh()` qui
>    l'acquitte fait donc créditer une trame **que l'utilisateur n'a jamais vue**, et le
>    moteur reçoit l'autorisation d'en émettre une de plus pour rien. Le numéro doit être
>    **capturé à la peinture**.
>
> Le cas `browser_credits_only_after_the_frame_has_been_composed` de cette tâche est rouge
> contre l'état livré par la tâche 3 (il exige `c->seq == 5`), et c'est le rouge à constater.

**Files:**
- Modify: `src/web/renderer/renderer.hpp`, `src/web/renderer/renderer.cpp`
- Modify: `src/apps/browser/browser.hpp`, `src/apps/browser/browser.cpp`
- Test: `tests/test_web_renderer.cpp`, `tests/test_browser.cpp` *(ajouts)*

**Interfaces:**
- Consumes: `web::Credit`, `web::Grid::seq` (tâche 1) ; `App::refresh_ms()`,
  `App::on_refresh()` (`app/app.hpp`).
- Produces: `TabState::credit` (bool) et `TabState::pending` (`std::optional<Grid>`) ;
  `WebApp::on_refresh()` ; `WebApp::refresh_ms()` rendant `kCreditWakeMs` **uniquement**
  tant qu'un acquittement est dû.

---

- [ ] **Step 1 : écrire le rouge côté moteur**

Ajouter à `tests/test_web_renderer.cpp` :

```cpp
TEST(web_renderer_holds_its_grid_until_the_credit_comes_back) {
  // LA PREMIERE EST GRATUITE, les suivantes se paient. Sans ce garde, un
  // moteur qui repeint plus vite que le lien SSH n'absorbe fait deborder
  // l'OutQueue du CLIENT -- 1 Mo -- et un debordement Dirty ferme la session.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));

  const std::string a = core.feed(request_bytes({ToEngine{Navigate{0, "un"}}}));
  const Grid* g1 = first_grid(decode_back(a));
  REQUIRE(g1 != nullptr);
  const uint32_t seq1 = g1->seq;

  const std::string b = core.feed(request_bytes({ToEngine{Navigate{0, "two_labels"}}}));
  CHECK(first_grid(decode_back(b)) == nullptr);   // pas de credit : rien ne sort

  const std::string c = core.feed(request_bytes({ToEngine{Credit{0, seq1}}}));
  const Grid* g2 = first_grid(decode_back(c));
  REQUIRE(g2 != nullptr);
  // SUPERSEDEE, JAMAIS PERDUE : c'est « deux » qui arrive, pas « un » a
  // nouveau, et surtout pas les deux a la suite.
  CHECK(row_text(*g2, 1).find("two_labels") != std::string::npos);
}

TEST(web_renderer_keeps_composing_while_a_window_is_minimised) {
  // LE PIEGE DU MINIMISE. refresh_ms() n'est honore que pour les fenetres
  // VISIBLES : une fenetre reduite ne rend plus aucun credit. Un moteur qui
  // ARRETERAIT de composer resterait bloque a vie, et rouvrirait la fenetre
  // sur l'etat d'il y a une heure. Il compose donc quand meme, et n'emet que
  // la derniere.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  const Grid* g1 = first_grid(decode_back(core.feed(request_bytes({ToEngine{Navigate{0, "a"}}}))));
  REQUIRE(g1 != nullptr);
  const uint32_t seq1 = g1->seq;

  for (int i = 0; i < 50; ++i) {
    const std::string rien = core.feed(request_bytes({ToEngine{KeyIn{0, static_cast<uint32_t>(i + 1), 2, U'z', 0}}}));
    REQUIRE(first_grid(decode_back(rien)) == nullptr);
  }

  const Grid* g2 = first_grid(decode_back(core.feed(request_bytes({ToEngine{Credit{0, seq1}}}))));
  REQUIRE(g2 != nullptr);
  // Cinquante frappes, UNE seule grille, et elle porte les cinquante.
  CHECK(row_text(*g2, 3).find("zzz") != std::string::npos);
}

TEST(web_renderer_ignores_a_credit_for_a_sequence_it_never_sent) {
  // UN CREDIT DU FUTUR NE DEBLOQUE RIEN. Sinon un demon confus -- ou un bogue
  // d'acquittement -- redonnerait au moteur le droit d'emettre en boucle,
  // c'est-a-dire exactement ce que ce mecanisme existe pour empecher.
  RendererCore core;
  (void)core.feed(request_bytes({ToEngine{Open{0}}, ToEngine{Viewport{0, 40, 10}}}));
  const Grid* g1 = first_grid(decode_back(core.feed(request_bytes({ToEngine{Navigate{0, "a"}}}))));
  REQUIRE(g1 != nullptr);
  (void)core.feed(request_bytes({ToEngine{Navigate{0, "b"}}}));
  const std::string rien = core.feed(request_bytes({ToEngine{Credit{0, g1->seq + 999}}}));
  CHECK(first_grid(decode_back(rien)) == nullptr);
}
```

Run: `cmake --build build-release -j"$(nproc)" && ./build-release/termos_tests web_renderer`
Expected: **FAIL** — `web_renderer_holds_its_grid_until_the_credit_comes_back` échoue sur
`CHECK(premiere_grille(relire(b)) == nullptr)` : le moteur de la tâche 3 émet à chaque
évènement, sans rien demander à personne.

- [ ] **Step 2 : le crédit côté moteur**

Dans `renderer.hpp`, `TabState` gagne deux champs :

```cpp
struct TabState {
  uint16_t cols = 0;
  uint16_t rows = 0;
  uint32_t seq = 0;
  uint32_t in_seq = 0;
  std::string url;
  std::string echo;
  bool dirty = false;

  // LE CREDIT : au plus UNE grille non acquittee par onglet. La premiere est
  // gratuite -- sans quoi rien ne demarrerait jamais.
  bool credit = true;
  // La derniere grille composee et pas encore emise. SUPERSEDEE, JAMAIS
  // PERDUE : un `optional` et non une file, parce qu'une file de grilles
  // completes serait une file de repeints perimes.
  std::optional<Grid> pending;
};
```

Dans `RendererCore::feed`, la branche `Credit` cesse d'être vide — **et c'est le changement
d'une ligne annoncé au §14.1, qui *est* la preuve de l'appelant** :

```cpp
                   [&](const Credit& m) {
                     auto it = tabs_.find(m.tab);
                     if (it == tabs_.end()) return;
                     // ACQUITTE PAR NUMERO, jamais « le dernier ». Un credit
                     // pour une trame qu'on n'a pas envoyee ne debloque rien.
                     if (m.seq != it->second.last_sent) return;
                     it->second.credit = true;
                   },
```

et la boucle d'émission devient :

```cpp
  std::string sortie;
  for (auto& [tab, st] : tabs_) {
    if (st.dirty) {
      st.dirty = false;
      // ON COMPOSE TOUJOURS, meme sans credit : c'est la parade au piege du
      // minimise. Ce qui est borne, c'est l'EMISSION, pas le travail.
      st.pending = compose(tab, st);
    }
    // STATUS SORT DE LA PORTE, ET C'EST LA DECISION QUI COMPTE ICI.
    //
    // Status porte l'echo d'`in_seq`, seul signal qui distingue « le moteur
    // travaille » -- ce qui est son droit, c'est meme toute la raison d'etre
    // du processus separe -- de « le moteur ne repond plus aux gestes », qui
    // ne l'est pas. Le gater derriere le credit serait CIRCULAIRE : un moteur
    // parfaitement sain, en attente d'un credit que l'App lui doit,
    // deviendrait indiscernable d'un moteur mort, et la bande d'attente de la
    // tache 11 se declencherait sur lui.
    //
    // Emis SUR CHANGEMENT SEULEMENT, et ce n'est pas un vecteur d'inondation :
    // `in_seq` ne bouge que quand le demon envoie une entree, `title` et `url`
    // qu'a la navigation. Le debit est donc borne par les gestes de
    // l'utilisateur -- exactement la meme borne que les KeyIn qui les causent.
    // ⚠️ AUCUNE GARDE DE VIEWPORT ICI, ET C'EST LE POINT. La ronde 2 a
    // montre qu'y remettre `if (st.cols != 0 && st.rows != 0)` -- ce qui
    // parait innocent -- REINTRODUIT la circularite dans un etat plus
    // etroit mais atteignable : une fenetre ouverte PUIS MINIMISEE avant sa
    // premiere composition n'a jamais recu de Viewport (la boucle de
    // composition saute les minimisees AVANT d'appeler on_resize), reste
    // FOCALISEE, continue donc de recevoir des frappes -- et le moteur, bien
    // vivant, n'emet plus rien du tout.
    //
    // La raison du silence-avant-viewport ne concerne QUE Grid, et le cas qui
    // l'exige le dit lui-meme : « une GRILLE de zero par zero n'est pas une
    // grille ». Un Status ne porte aucune geometrie -- titre, url, echo
    // d'in_seq -- donc il ne peut pas faire peindre a l'App une page qui n'a
    // jamais existe. Les deux cas de silence sont resserres de « aucune
    // sortie » a « aucune Grid ».
    const Status maintenant{tab, st.in_seq, "Navigateur", st.url};
    if (!st.last_status.has_value() || !same_status(*st.last_status, maintenant)) {
      sortie += encode(FromEngine{maintenant});
      st.last_status = maintenant;
    }

    if (!st.credit || !st.pending.has_value()) continue;
    st.credit = false;
    st.last_sent = st.pending->seq;
    sortie += encode(FromEngine{*st.pending});
    st.pending.reset();
  }
  return sortie;
```

(`uint32_t last_sent = 0;` s'ajoute à `TabState`, et `renderer.hpp` inclut `<optional>`.)

Run: `./build-release/termos_tests web_renderer`
Expected: **PASS**, 11 cas.

- [ ] **Step 3 : écrire le rouge côté démon**

Ajouter à `tests/test_browser.cpp` :

```cpp
TEST(browser_credits_only_after_the_frame_has_been_composed) {
  // LE CREDIT N'EST PAS EMIS A LA RECEPTION, et c'est tout le mecanisme.
  // L'emettre a la reception calerait la cadence sur la vitesse du MOTEUR ;
  // l'emettre apres composition la cale sur le plus lent des trois -- le
  // moteur, le FrameClock a 33 ms, et le debit reel du lien SSH.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 5;
  m.envoyer(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);
  CHECK_EQ(count_of<web::Credit>(m.recu()), 0);   // recue, pas encore peinte

  Surface s(40, 10);
  app.render(s.root());
  // render() N'ECRIT RIEN. Le §6.4 le pose comme une regle, et c'est la meme
  // qui garde le demon vivant : render() ne touche ni au disque ni au reseau.
  CHECK_EQ(count_of<web::Credit>(m.recu()), 0);
  CHECK_EQ(app.refresh_ms(), 1);                // un acquittement est du

  app.on_refresh();
  const auto vus = m.recu();
  REQUIRE_EQ(count_of<web::Credit>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* c = std::get_if<web::Credit>(&msg)) CHECK_EQ(c->seq, 5u);
  }
  CHECK_EQ(app.refresh_ms(), -1);               // et plus rien a faire
}

TEST(browser_does_not_credit_a_frame_it_never_painted) {
  // Une grille recue mais jamais peinte -- fenetre minimisee, fenetre
  // recouverte -- ne rend AUCUN credit. C'est ce qui empeche le moteur de
  // repeindre dans le vide pour une fenetre que personne ne regarde.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  web::Grid g = grid_saying(40, 8, 0, "salut");
  g.seq = 9;
  m.envoyer(web::FromEngine{g});
  (void)app.on_io(1, EPOLLIN);

  app.on_refresh();   // reveil sans peinture prealable
  CHECK_EQ(count_of<web::Credit>(m.recu()), 0);
  CHECK_EQ(app.refresh_ms(), -1);
}

TEST(browser_credits_the_newest_frame_when_several_arrived_before_a_paint) {
  // Deux grilles avant une seule peinture : c'est la SECONDE qui est peinte,
  // donc la seconde qu'on acquitte. Acquitter la premiere laisserait le
  // moteur croire que la seconde attend encore -- et il ne renverrait plus
  // rien.
  FauxMoteur m;
  WebApp app(m.lanceur());
  FakeHost host;
  app.attach(host);
  app.on_resize(Size{40, 10});
  (void)m.recu();

  web::Grid a = grid_saying(40, 8, 0, "un");
  a.seq = 1;
  web::Grid b = grid_saying(40, 8, 0, "two_labels");
  b.seq = 2;
  m.envoyer(web::FromEngine{a});
  m.envoyer(web::FromEngine{b});
  (void)app.on_io(1, EPOLLIN);

  Surface s(40, 10);
  app.render(s.root());
  app.on_refresh();

  const auto vus = m.recu();
  REQUIRE_EQ(count_of<web::Credit>(vus), 1);
  for (const auto& msg : vus) {
    if (const auto* c = std::get_if<web::Credit>(&msg)) CHECK_EQ(c->seq, 2u);
  }
}
```

Run: `./build-release/termos_tests browser`
Expected: **FAIL** — `browser_credits_only_after_the_frame_has_been_composed` échoue sur
`CHECK_EQ(app.refresh_ms(), 1)`, la tâche 3 rendant `-1` en toutes circonstances.

- [ ] **Step 4 : le crédit côté démon**

`browser.hpp` gagne `void on_refresh() override;` et un membre `uint32_t ack_due_ = 0;`.
`browser.cpp` :

```cpp
void WebApp::render(View v) {
  draw_chrome(v);
  if (!have_grid_) return;

  // ... la boucle de blit ecrite en entier a la tache 3, inchangee : elle
  // parcourt grid_.rows_data et pose chaque plage dans v.sub(content_rect) ...

  // POSE L'ACQUITTEMENT, N'ECRIT RIEN. La trame que le demon compose en ce
  // moment meme contient desormais cette grille ; c'est CA qu'on acquitte, et
  // c'est pour cela que le credit ne peut pas partir d'ici : render() ne doit
  // toucher ni au disque ni au reseau.
  ack_due_ = grid_.seq;
}

int WebApp::refresh_ms() const {
  // -1 AU REPOS, et c'est un critere de fin du jalon (§14.5, critere 6). Le
  // seul reveil que ce navigateur demande est celui qui lui sert a rendre le
  // credit de la trame qu'il vient de peindre.
  return ack_due_ != 0 ? kCreditWakeMs : -1;
}

void WebApp::on_refresh() {
  if (ack_due_ == 0) return;
  // VIDER LE DU AVANT D'ENVOYER, jamais apres. `refresh_ms()` rend
  // kCreditWakeMs tant que ack_due_ est pose, et Session::refresh_delay_ms()
  // prend le MINIMUM sur toutes les fenetres : un ack_due_ qui ne retomberait
  // pas -- moteur mort, tuyau plein, envoi echoue -- ferait tourner le demon
  // entier a un reveil par milliseconde, POUR TOUJOURS. C'est trait pour
  // trait le defaut de boucle active mesure a 201 jiffies / 2 s au jalon 1.
  //
  // Un credit perdu ne coute qu'une trame ; une boucle active coute le
  // bureau. L'ordre des deux lignes est donc la decision, pas un detail.
  const uint32_t seq = ack_due_;
  ack_due_ = 0;
  send(web::ToEngine{web::Credit{kTab, seq}});
}
```

⚠️ **`ack_due_ == 0` comme « rien à faire » suppose qu'aucune grille ne porte le numéro 0.**
C'est vrai — `compose()` fait `++st.seq` avant d'écrire, donc la première grille porte 1 —
et `web_renderer_sequence_numbers_never_repeat` le garde. **Le dire ici en commentaire**,
sinon le jour où quelqu'un fait repartir `seq` de zéro, le premier repeint de chaque page ne
sera jamais acquitté et le navigateur se figera après une trame.

Run: `./build-release/termos_tests browser`
Expected: **PASS**, 10 cas.

- [ ] **Step 5 : la preuve qu'au repos le démon ne tourne pas à vide**

```bash
./build-release/termos &   # NON : jamais de commande detachee sur ce projet
```

⚠️ **Surtout pas.** Passer par la sonde, qui lève son propre démon marqué par
`TERMOS_BOOT_ID` :

```bash
python3 -u - <<'SONDE'
import sys; sys.path.insert(0, "tools")
import sonde

pid, fd = sonde.spawn()                 # rend (pid du CLIENT, fd du pty)
sonde.suivre(fd, 1.5)
sonde.ouvrir(fd, "nav")                 # Ctrl+A, Espace, « nav », Entree
ok, ecran = sonde.grid_has(fd, "Navigateur", 3.0)
print("fenetre ouverte :", ok)

# LE PID DU DEMON, PAS CELUI DU CLIENT. spawn() rend le pid du client ;
# mesurer celui-la donnerait le temps CPU du mauvais processus -- c'est
# exactement le piege « ne jamais identifier un processus au juge » du §9
# de REPRISE.md. daemon_pid() le retrouve par TERMOS_BOOT_ID.
dpid = sonde.daemon_pid()
avant = sonde.jiffies(dpid)
sonde.suivre(fd, 3.0)                   # trois secondes de silence
apres = sonde.jiffies(dpid)
print("jiffies du demon sur 3 s au repos :", apres - avant)

sonde.close(pid, fd)
SONDE
```

> ⚠️ **L'API de `tools/sonde.py`, telle qu'elle est VRAIMENT.** La première rédaction de ce
> plan en avait inventé la moitié : `spawn()` rend un **couple `(pid, fd)`**, pas un objet ;
> `trouve()` cherche dans une **liste de lignes**, pas dans une poignée de démon ; et
> `attendre()` **n'existe pas** — c'est `suivre(fd, secondes)`. Les fonctions réelles sont
> `spawn`, `daemon_pid`, `kill_daemon`, `read_for`, `jiffies`, `close`, `screen`,
> `title_row`, `repaint`, `open_terminal`, `grid_has`, `suivre`, `clic`, `glisser`,
> `trouve`, `montre`, `ouvrir`. **Les lire avant d'en appeler une.**

Attendu : **de l'ordre de 12 jiffies / 3 s**, c'est-à-dire la mesure du widget de fond
d'écran **seule** (mesure du 13 août 2026, identique à zéro, un ou deux terminaux ouverts).
Un navigateur ouvert et au repos ne doit **rien** y ajouter.

⚠️ Avant de lancer : relever le pid du bureau (`~/.local/bin/termos --status`), lancer, et
vérifier que **le même pid vit toujours**. Quatre sondes ont tué le bureau vivant de cette
machine.

- [ ] **Step 6 : campagne de mutation, puis commit**

```bash
cp tools/mutation.py /var/tmp/camp_t4.py
# FILES = ["src/web/renderer/renderer.cpp", "src/apps/browser/browser.cpp"]
# FILTERS = ["web_renderer", "browser"]
DRY=1 python3 /var/tmp/camp_t4.py && python3 -u /var/tmp/camp_t4.py > /var/tmp/camp_t4.log
```

```bash
git add src/web/renderer src/apps/browser tests/test_web_renderer.cpp tests/test_browser.cpp
git commit -m "feat(navigateur): un credit d'une trame, cale sur le plus lent des trois"
```

---

# Tâche 5 — La mort du moteur

**Trois morts, trois traitements, et AUCUN `waitpid`** — l'`App` passe par
`Host::watch_child` + `App::on_child_exit`, parce que `waitpid` est global au processus et
que deux applications qui appelleraient `waitpid(-1)` chacune de leur côté se voleraient
mutuellement leurs enfants.

| La mort | Ce qu'on fait |
|---|---|
| **Crash / OOM / sortie** | La fenêtre reste, **la dernière grille peinte reste**, et une bande d'une ligne apparaît avec `[Recharger]`. **Pas d'écran blanc** — indiscernable d'une page vide — et **pas de relance automatique** |
| **Moteur félon** (`FromEngineDecoder::failed()`, tag inconnu compris) | `SIGKILL` au groupe, bande, ligne au journal |
| **Blocage** | Ce n'est **pas** une mort : le moteur a le droit de bloquer. Tâche 11 |

⚠️ **Deux signaux, ordre NON garanti.** `on_child_exit` et l'`EOF`/`EPOLLHUP` sur le
socketpair arrivent dans un ordre que rien ne fixe. **Le traitement doit être idempotent**,
et c'est le genre de chose qu'on croit avoir écrit jusqu'à ce qu'un test le dise.

> 🔴 **CE QUE CETTE TACHE A APPRIS, ET QUI VAUT POUR TOUT LE CHANTIER.**
> `RLIMIT_FSIZE = 0`, posé par le bac à sable de la tâche 2, tuait le moteur par `SIGXFSZ`
> à sa **toute première écriture de journal**. La justification de la tâche 2 — « il n'écrit
> rien » — était vraie **à la tâche 2**, et fausse dès que celle-ci lui donne un journal.
>
> **Aucun test unitaire ne pouvait le voir** : le lanceur injecté ne lance jamais de vrai
> processus, donc toute la suite bouchonne exactement la frontière où le défaut vit. Seule
> la sonde bout-en-bout l'a attrapé.
>
> ⚠️ **Un test qui bouchonne une frontière ne peut rien voir de ce qui se passe À TRAVERS
> elle.** C'est la même famille que le défaut signature du §9 bis, prise par l'autre bout —
> et c'est l'argument le plus fort de ce jalon en faveur des sondes.
>
> Conséquence permanente : `kMaxFileSize` (`spawn.cpp`) doit rester **au-dessus** de
> `kJournalMaxBytes` (`daemon/journal.hpp`). Les deux sont couplées par un **commentaire**,
> pas par le code — `apps/browser` ne doit pas apprendre à connaître `daemon/`. Or ce projet
> écrit noir sur blanc, dans `proto.hpp`, que *« deux copies entretenues à la main auraient
> pu diverger sans qu'aucun avertissement du compilateur ne le signale »*. **Un cas de test
> épingle donc la relation** : `tests/` n'est pas scanné par `couches.py` et peut inclure les
> deux en-têtes sans rien violer.

**Files:**
- Create: `src/apps/browser/band.hpp`, `src/apps/browser/band.cpp`
- Modify: `src/apps/browser/browser.hpp`, `src/apps/browser/browser.cpp`
- Modify: `src/web/renderer/renderer.hpp`, `src/web/renderer/renderer.cpp` (le journal **du
  moteur** — voir l'étape 3)
- Modify: `tools/couches.py` (l'exception nommée `web/renderer → daemon`)
- Test: `tests/test_browser_band.cpp`, `tests/test_browser.cpp` *(ajouts)*

**Interfaces:**
- Consumes: `sshos::RestartBudget` (`client/restart.hpp`) côté `WebApp` ;
  `sshos::Journal`, `sshos::arm_crash_note` (`daemon/journal.hpp`) et
  `sshos::user_data_dir()` (`common/paths.hpp`) **côté moteur uniquement**.
- Produces:
  - `struct sshos::BandButton { std::string label; Rect rect; };`
  - `class sshos::ErrorBand` — `void layout(Rect row, std::string_view message,
    const std::vector<std::string>& labels)`, `void draw(View v) const`,
    `[[nodiscard]] int hit(int x, int y) const` (indice du bouton, ou `-1`).

---

- [ ] **Step 1 : la bande, et le défaut qu'elle a le devoir de ne pas refaire**

⚠️ **Le 20 août 2026, `Modal` ne dimensionnait son cadre que pour ses boutons PAR DÉFAUT.**
Mesuré sur « Plus tard / Reinstaller depuis GitHub » : `[ Plus tard ]` **entièrement dehors,
zéro cellule cliquable**, et `hit()` rendant `Confirm` sur presque toute la largeur du
cadre — un clic à côté lançait la réinstallation. La parade n'est pas de faire attention,
c'est la **discipline** : `layout()` calcule **une fois**, `draw()` et `hit()` relisent la
**même** géométrie mémorisée.

Créer `tests/test_browser_band.cpp` **avant** le code :

```cpp
#include "apps/browser/band.hpp"

#include <string>
#include <vector>

#include "harness.hpp"
#include "render/surface.hpp"

using namespace sshos;

namespace {
std::vector<std::string> two_labels() { return {"Recharger", "Fermer"}; }
}  // namespace

TEST(browser_band_every_drawn_button_is_clickable_at_the_place_it_was_drawn) {
  // LA PROPRIETE QUI COMPTE, ET LA SEULE : pour CHAQUE cellule peinte d'un
  // bouton, hit() doit rendre ce bouton. C'est ce qu'un test « le bouton
  // existe » ne dit pas, et c'est exactement ce qui manquait a Modal.
  ErrorBand b;
  b.layout(Rect{0, 5, 40, 1}, "le moteur s'est arrete", two_labels());

  Surface s(40, 10);
  b.draw(s.root());

  for (int i = 0; i < static_cast<int>(two_labels().size()); ++i) {
    const Rect r = b.button_rect_for_tests(i);
    REQUIRE(r.w > 0);
    for (int x = r.x; x < r.x + r.w; ++x) {
      REQUIRE_EQ(b.hit(x, r.y), i);
    }
  }
}

TEST(browser_band_never_draws_a_button_outside_its_row) {
  // Le cas de Modal, transpose : des libelles longs sur une bande etroite.
  ErrorBand b;
  b.layout(Rect{0, 3, 24, 1}, "un message tres long qui ne tient pas",
           {"Reinstaller depuis GitHub", "Plus tard"});
  for (int i = 0; i < 2; ++i) {
    const Rect r = b.button_rect_for_tests(i);
    if (r.w == 0) continue;   // un bouton qui ne tient pas n'est PAS dessine
    CHECK(r.x >= 0);
    CHECK(r.x + r.w <= 24);
  }
}

TEST(browser_band_hit_misses_everywhere_no_button_was_drawn) {
  ErrorBand b;
  b.layout(Rect{0, 5, 40, 1}, "message", two_labels());
  CHECK_EQ(b.hit(0, 5), -1);      // sur le message
  CHECK_EQ(b.hit(20, 4), -1);     // au-dessus de la bande
  CHECK_EQ(b.hit(20, 6), -1);     // en dessous
}

TEST(browser_band_without_layout_is_inert) {
  // Ni dessin, ni clic. Une bande qui repondrait a hit() avant d'avoir ete
  // disposee rendrait un bouton cliquable la ou rien n'est peint -- le
  // defaut de Modal a l'envers, et tout aussi mauvais.
  ErrorBand b;
  Surface s(20, 4);
  b.draw(s.root());
  CHECK_EQ(s.text_row(0).find_first_not_of(' '), std::string::npos);
  CHECK_EQ(b.hit(3, 0), -1);
}
```

Run: `cmake --build build-release -j"$(nproc)" 2>&1 | tail -3`
Expected: **FAIL** — `fatal error: apps/browser/band.hpp: No such file or directory`.

- [ ] **Step 2 : écrire `band.{hpp,cpp}`**

La règle d'écriture, en une phrase : **`layout()` remplit `buttons_`, `draw()` et `hit()` ne
lisent que `buttons_`, et rien d'autre ne calcule une position.** Les boutons sont posés
depuis la **droite**, dans l'ordre inverse ; celui qui ne tient pas reçoit `w = 0` et n'est
ni dessiné ni cliquable — **jamais dessiné hors du cadre**.

```cpp
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "render/cell.hpp"
#include "render/surface.hpp"

namespace sshos {

// LA BANDE D'UNE LIGNE qui apparait quand le moteur est mort ou bloque, avec
// ses boutons.
//
// ELLE VIT DANS L'App, PAS DANS LE MOTEUR (§6.5), et c'est la decision qui
// compte : un bouton « Recharger » dessine par le processus qu'il doit
// relancer ne sert a rien.
//
// LA DISCIPLINE, ET ELLE N'EST PAS NEGOCIABLE : layout() calcule UNE FOIS,
// draw() et hit() relisent la MEME geometrie memorisee. Le 20 aout 2026,
// Modal dimensionnait son cadre pour ses boutons PAR DEFAUT alors que
// cancel_rect() et confirm_rect() se posaient a partir des libelles REELS :
// « [ Plus tard ] » etait peint sur le bureau, entierement hors du cadre,
// zero cellule cliquable, et hit() rendait Confirm sur presque toute la
// largeur -- un clic a cote lancait la reinstallation.
//
// ⚠️ Ce n'est PAS shell/Modal ni shell/Menu reutilises, et c'est delibere :
// Menu est le LANCEUR du bureau, avec sa boite de recherche et son filtrage
// incremental, et MenuItem n'a pas de colonne de raccourci. Lui en ajouter
// une toucherait les goldens du bureau. Ce qui est partage, c'est la
// discipline ci-dessus, pas le code.
struct BandButton {
  std::string label;
  Rect rect;   // w == 0 : ne tient pas, donc ni dessine ni cliquable
};

class ErrorBand {
 public:
  void layout(Rect row, std::string_view message, const std::vector<std::string>& labels);
  void draw(View v) const;

  // Indice du bouton sous (x, y), ou -1. Coordonnees de la VUE, les memes que
  // celles que draw() a recues.
  [[nodiscard]] int hit(int x, int y) const;

  Rect button_rect_for_tests(int i) const;

 private:
  Rect row_{};
  bool laid_out_ = false;
  std::string message_;
  std::vector<BandButton> buttons_;
};

}  // namespace sshos
```

- [ ] **Step 3 : brancher la bande, le journal et le budget dans `WebApp`**

⚠️ **Le journal appartient au MOTEUR, pas à l'`App`**, et c'est le §7 qui le dit : *« le
moteur ouvre **son propre** `Journal` »*. Le mettre côté démon serait doublement faux — le
démon a déjà le sien, et un journal tenu par le survivant ne peut pas raconter la mort de
l'autre.

Donc dans `src/web/renderer/renderer.cpp`, au tout début de `run_renderer()` :

```cpp
// LE MOTEUR OUVRE SON PROPRE JOURNAL, sur <donnees>/web-journal.log.
//
// CE QU'IL NE PEUT PAS DIRE EST CE QUI LE REND UTILE : un SIGKILL n'ecrit
// rien, par construction. Une vie qui commence par une ligne « demarrage » et
// ne se termine par AUCUNE est donc la signature d'une mort brutale --
// typiquement le tueur de memoire, ce qui est exactement ce qu'on veut savoir
// apres avoir mis ce processus a oom_score_adj = +500.
//
// arm_crash_note() ecrit une derniere ligne sur SIGSEGV/BUS/FPE/ABRT puis
// relance le signal. ⚠️ Il NE TOUCHE PAS a un signal deja pris en charge :
// sous ASan/UBSan, le gestionnaire de la bibliotheque produit un rapport bien
// plus riche, et l'ecraser serait une perte seche.
RealPlatform plat;
Journal journal(plat, web_journal_path());   // declaree dans renderer.hpp
journal.note("demarrage pid=" + to_decimal(static_cast<unsigned>(::getpid())));
arm_crash_note(journal.path());
```

⚠️ **Cela crée une arête `web/renderer → daemon/journal`**, et `tools/couches.py` doit la
porter comme **exception NOMMÉE**, pas la découvrir. La raison : `Journal` est de
l'infrastructure qui vit sous `daemon/` pour des raisons historiques — le démon a été le
premier à en avoir besoin. **Le correctif propre est de le promouvoir dans `common/`** (comme
`oom.hpp` et `paths.hpp`, qui sont exactement de la même nature), et il est **différé
délibérément** : ce jalon a assez de pièces mobiles, et le déplacement touche les fichiers du
démon. À noter dans `docs/REPRISE-NAVIGATEUR.md` comme dette assumée, pas comme oubli.

Côté `WebApp`, `browser.hpp` gagne seulement :

```cpp
  ErrorBand band_;
  RestartBudget restarts_;   // MEME FORME que src/client/restart.hpp
```

⚠️ **Le budget de relance ne borne QUE LE STÉRILE.** C'est la leçon littérale du commit
`6ab3a2e` : `RestartBudget` a été écrit parce qu'une boucle qui croyait borner un
emballement bornait en réalité les redémarrages de **toute la vie du processus**, et
refusait le second **sans même essayer**. Ici : un moteur qui a **servi** — une grille
peinte, un geste traité — remet le compte à zéro. **Ne jamais compter les relances que
l'utilisateur demande** : chacune lui coûte un clic, et rationner ses clics n'a aucun sens.

- [ ] **Step 4 : les cas de la mort, dans `tests/test_browser.cpp`**

Les cinq cas à écrire, chacun avec ce qu'il prouve :

| Cas | Ce qu'il prouve |
|---|---|
| `browser_keeps_the_last_painted_grid_when_the_engine_dies` | **Pas d'écran blanc.** Un écran blanc est indiscernable d'une page vide |
| `browser_shows_a_band_naming_the_dead_engine` | La bande apparaît, avec `[Recharger]`, et **le message dit lequel** |
| `browser_death_is_idempotent_whichever_signal_arrives_first` | `on_child_exit` puis `EPOLLHUP`, **et l'inverse** : un seul message, une seule bande, aucun double décompte |
| `browser_never_restarts_the_engine_by_itself` | Aucune relance automatique. La bande attend un **clic** |
| `browser_reload_after_a_fruitful_session_is_never_refused` | Le budget ne borne **que le stérile** — dix relances après dix sessions qui ont servi passent toutes |

- [ ] **Step 5 : la sonde de la mort, et le zombie**

```bash
python3 -u tools/verif_moteur_meurt.py
```

Elle doit vérifier, dans cet ordre : le moteur existe (`ps --ppid <démon>`) · `kill -9` ·
**la fenêtre survit** · la bande porte le bon texte · le bureau **répond encore** (un clic
ailleurs marche) · **aucun `Z`** dans `ps -o stat` · `jiffies()` montre que le démon **ne
tourne pas à vide**.

⚠️ **Marquée par `TERMOS_BOOT_ID`, relu dans `/proc/PID/environ`.** Le bureau installé porte
`--daemon` et l'uid de l'utilisateur : toute sonde qui énumère les démons par ce motif le
trouve, le tue, **et emporte la session de travail qui tourne dedans**. Quatre l'ont fait.

- [ ] **Step 6 : campagne, puis commit**

```bash
git add src/apps/browser tests/test_browser_band.cpp tests/test_browser.cpp \
        tools/verif_moteur_meurt.py
git commit -m "feat(navigateur): la mort du moteur ne coute ni le bureau, ni un zombie, ni un ecran blanc"
```

---

# Phase 2 — remplir la tranche (tâches 6 à 12)

> **Le niveau de détail change ici, et c'est une décision, pas un essoufflement.**
>
> Les tâches 0 à 5 portent leur code en entier parce qu'elles **fixent des interfaces que
> tout le reste consomme**, parce qu'elles sont les prochaines à s'exécuter, et parce que
> leurs pièges (l'ordre d'évaluation de `u16()`, l'ordre non garanti des deux signaux de
> mort, la géométrie mémorisée d'un bouton cliquable) ne se devinent pas.
>
> Les tâches 6 à 12 portent leurs **en-têtes en entier** — c'est-à-dire leurs interfaces,
> qui sont ce dont un exécutant a réellement besoin — plus la liste complète de leurs cas de
> test et ce que chacun prouve. Leurs **corps**, eux, sont dictés par des vecteurs publics
> (les ~700 cas WHATWG) ou par une section de la spec qui les spécifie déjà. Écrire
> aujourd'hui le corps d'un analyseur d'URL avant que ses vecteurs ne soient dans l'arbre
> serait de la fiction : il ne ressemblerait pas à ce qui sera écrit, et un exécutant qui le
> recopierait ferait moins bien que s'il lisait les vecteurs.
>
> **Ce qui n'est jamais abrégé** : les interfaces, les cas de test, les critères
> d'acceptation, et les pièges.

---

# Tâche 6 — `Interrupt` : la couture posée avant qu'il y ait quoi que ce soit à interrompre

**Pourquoi maintenant, alors qu'aucune boucle du J1 ne dure.** Un moteur écrit en ligne
droite **n'est pas interruptible**, et le rendre interruptible après coup est une
**réécriture de chaque boucle** (§14.3). Coût aujourd'hui : zéro. Coût au J4 : le tokeniseur,
la cascade, la mise en page et l'interprète, tous.

**Files:** Create `src/web/engine/interrupt.hpp`, `src/web/engine/interrupt.cpp` ·
Test: `tests/test_web_interrupt.cpp`

**Interfaces:**

```cpp
#pragma once

#include <cstddef>
#include <functional>

namespace sshos::web {

// LA COUTURE D'INTERRUPTION. Passee PAR REFERENCE dans toute boucle longue
// des la premiere ligne : Loader::poll, l'analyse, la mise en page,
// l'interprete.
//
// Le moteur a LE DROIT de bloquer -- c'est la decision 3.3, et c'est ce qui
// lui permet de faire du DNS, que le demon ne pourrait pas faire du tout.
// Mais « Stop », naviguer ailleurs, redimensionner et fermer doivent aboutir.
//
// LA SOURCE EST INJECTEE, et rend vrai quand un arret a ete demande. En
// production elle draine le socketpair ; dans un test c'est une lambda. Elle
// n'est consultee qu'un passage sur kPollInterval, ce qui rend stopped()
// gratuit dans le corps chaud d'une boucle.
class Interrupt {
 public:
  using Source = std::function<bool()>;

  // Une Interrupt SANS source ne s'arrete jamais, et c'est le bon defaut :
  // un appelant qui oublie d'en fournir une obtient le comportement d'avant
  // cette classe, pas un moteur qui s'arrete tout seul.
  explicit Interrupt(Source src = {});

  // A APPELER DANS TOUTE BOUCLE LONGUE.
  void poll();

  // ARME L'ARRET. La Source et cette methode ne font PAS le meme travail, et
  // il faut les deux : la Source est la POMPE -- elle lit le socketpair sans
  // bloquer pendant qu'un travail long tourne, ce qui est la seule facon
  // qu'un Stop parvienne au moteur occupe -- et request_stop() est le
  // DRAPEAU que leve le decodage de ce Stop. Une pompe sans drapeau ne peut
  // rien conclure ; un drapeau sans pompe n'est jamais leve pendant le seul
  // moment ou il servirait.
  void request_stop() { stopped_ = true; }

  [[nodiscard]] bool stopped() const { return stopped_; }

  // Pour le moteur, entre deux navigations.
  void reset();

  // Un passage sur combien consulte reellement la source. 256 : assez rare
  // pour ne rien couter dans une boucle de tokeniseur, assez frequent pour
  // qu'un « Stop » aboutisse en bien moins que les 100 ms exigees.
  static constexpr size_t kPollInterval = 256;

  size_t polls_for_tests() const { return polls_; }

 private:
  Source src_;
  size_t ops_ = 0;
  size_t polls_ = 0;
  bool stopped_ = false;
};

}  // namespace sshos::web
```

**Les cas, et ce que chacun prouve :**

| Cas | Ce qu'il prouve |
|---|---|
| `web_interrupt_without_a_source_never_stops` | Le défaut sûr : oublier la source ne fabrique pas un moteur qui s'arrête tout seul |
| `web_interrupt_consults_its_source_once_per_interval` | Le corps chaud ne paie pas : 1 024 `poll()` → 4 consultations |
| `web_interrupt_stays_stopped_once_stopped` | Un arrêt ne se « dé-demande » pas tout seul ; seul `reset()` le lève |
| `web_interrupt_request_stop_needs_no_source` | Le drapeau et la pompe sont indépendants : `request_stop()` marche sur une `Interrupt` sans source, et c'est ce que la branche `Stop` du moteur utilise |
| `web_interrupt_stops_a_ten_second_loop_in_far_less_than_a_hundred_ms` | **Le critère du §14.3**, mesuré : une boucle synthétique de 10 s doit sortir en < 100 ms |
| `web_interrupt_reset_clears_the_operation_counter` | Sans ça, la première navigation après un arrêt hériterait d'un compteur à 255 et consulterait la source au premier tour — inoffensif, mais le test fige l'intention |

⚠️ **Le cas de temps est le seul de ce jalon qui mesure une horloge.** Marge généreuse
(100 ms exigées, boucle réglée pour durer 10 s), et **s'il devient instable, le relancer
avant de creuser** : la machine compile et fait tourner des conteneurs en parallèle (fil
n° 1 du 19 août).

---

# Tâche 7 — `Page` et `PlainTextPage`

**Ce que la page doit rendre :** un texte brut replié à la largeur du viewport, défilable,
et dont on peut extraire une **plage de texte source** — pas la grille (§12).

⚠️ **Le défilement ne relance JAMAIS la mise en page.** Il ne change que l'origine de
peinture. C'est ce qui rend un défilement fluide possible et une relayout par trame
impossible : repeindre 100×36 depuis une liste d'affichage ≈ **50 µs**, une mise en page
complète ≈ **1 ms**, le budget de trame est **33 ms**.

⚠️ **`text_in_range()` et `source_at()` existent DÈS LE J1 SANS AUCUN APPELANT DE
PRODUCTION, et c'est une orpheline DÉCLARÉE — pas un oubli.** Rien ne copie de texte au J1 ;
leur premier appelant arrive avec la sélection, au J4 au plus tôt. Le §9 bis de
`REPRISE.md` interdit qu'une méthode naisse sans appelant, donc cette exception doit porter
sa raison, sur place dans le code, exactement comme `Pty::saw_eof()` et `set_cloexec()`.

**La raison, et ce n'est pas celle qu'on croit.** L'argument faible serait « le §17.2 a
tranché que le bureau possède la sélection » : un accesseur de lecture peut toujours
s'ajouter plus tard, donc cela ne justifie rien. **L'argument qui tient est structurel** :
la seule façon d'implémenter ces deux méthodes est que la mise en page **conserve la
correspondance entre chaque rangée produite et l'offset source dont elle vient**. Sans
elles, un implémentateur ne garde que les lignes repliées et jette les offsets — et cette
correspondance-là, le §12 le dit, **ne se reconstitue pas** après coup depuis une grille de
cellules. Les deux méthodes ne sont donc pas de l'anticipation : elles sont la **contrainte
qui force la structure de données à être la bonne**, et leurs deux cas de test
(`..._returns_the_source_not_the_grid`, `..._survives_a_resize`) sont ce qui la vérifie.

⚠️ **Un test qui appelle la méthode lui-même ne teste jamais son appelant** (§9 bis, défaut
n° 10) : ces deux cas prouvent que la correspondance existe, **pas** que quelqu'un s'en
sert. C'est assumé, et c'est pour ça que l'exception est déclarée ici, dans le tableau « ce
qui reste ouvert » du jalon, et dans le code.

**Files:** Create `src/web/engine/page.hpp`, `src/web/engine/page.cpp` ·
Test: `tests/test_web_page.cpp`

**Interfaces:**

```cpp
namespace sshos::web {

// Une position dans le texte SOURCE, jamais dans la grille.
struct SourcePos { size_t offset = 0; };

// Le contrat que toute page rendra : celle-ci, puis le document HTML au J4.
class Page {
 public:
  virtual ~Page() = default;

  // Recalcule la mise en page pour cette largeur.
  //
  // INTERRUPTIBLE DES SA PREMIERE LIGNE DE CODE, et la granularite est
  // celle du GLYPHE, pas celle de la ligne de texte : un document d'une
  // seule ligne tres longue -- un fichier minifie, une ligne de journal
  // enorme -- est un cas parfaitement ordinaire, et il ne doit pas rendre
  // la mise en page ininterruptible. Interrupt::poll() est concu pour etre
  // gratuit dans un corps chaud (une consultation sur kPollInterval), donc
  // la boucle de repli l'appelle elle aussi. Voir Interrupt.
  virtual void layout(uint16_t cols, Interrupt& in) = 0;

  // Peint la fenetre [scroll, scroll + rows) dans la grille. NE RELAYOUTE
  // JAMAIS : c'est la propriete qui rend le defilement fluide.
  virtual void paint(Grid& out, uint16_t scroll, uint16_t rows) const = 0;

  // Nombre total de rangees apres mise en page -- ce dont la barre de
  // defilement a besoin.
  [[nodiscard]] virtual uint32_t height() const = 0;

  // LE TEXTE SOURCE d'une plage, JAMAIS la grille (§12). Sur un ilot pixel
  // la grille rendrait un mur de ▀, et sur un « e » decompose elle rendrait
  // « e » tout court.
  [[nodiscard]] virtual std::string text_in_range(SourcePos a, SourcePos b) const = 0;

  // La position source de la cellule (x, y) de la fenetre peinte, ou nullopt.
  [[nodiscard]] virtual std::optional<SourcePos> source_at(uint16_t x, uint16_t y,
                                                           uint16_t scroll) const = 0;
};

class PlainTextPage : public Page { /* … */ };

}  // namespace sshos::web
```

**Les cas, et ce que chacun prouve :**

| Cas | Ce qu'il prouve |
|---|---|
| `web_page_wraps_at_the_viewport_width` | Le repli, et il se refait à chaque largeur |
| `web_page_breaks_on_a_space_rather_than_mid_word` | Le repli est *lisible*, pas seulement correct |
| `web_page_breaks_mid_word_when_a_word_is_wider_than_the_viewport` | Le cas dégénéré ne perd pas de caractères |
| `web_page_counts_a_wide_glyph_as_two_columns` | `char_width`, pas `size()`. Une ligne de kanjis déborderait sinon d'un facteur deux |
| `web_page_scrolling_does_not_relayout` | **La propriété qui décide de tout** : compteur de `layout()` inchangé après 100 défilements |
| `web_page_paints_nothing_above_the_scroll_origin` | Le défilement est une origine, pas un découpage approximatif |
| `web_page_text_in_range_returns_the_source_not_the_grid` | §12 : un texte replié rend la source **sans** les retours à la ligne introduits par le repli |
| `web_page_source_at_survives_a_resize` | Une sélection posée avant un redimensionnement désigne toujours le même texte |
| `web_page_layout_stops_when_interrupted` | La couture de la tâche 6 a un **appelant réel** — c'est le changement d'une ligne qui le prouve |
| `web_page_handles_crlf_and_a_missing_final_newline` | Les deux formes de fichier réel |
| `web_page_replaces_control_characters_it_cannot_render` | Un `\033` dans un fichier texte ne doit **jamais** atteindre la grille : `web/wire` valide déjà le point de code, mais la page ne doit pas lui envoyer un octet qui déplacerait le curseur si quelqu'un court-circuitait un jour la validation |

---

# Tâche 8 — `web/url` et les ~700 cas WHATWG

**Le meilleur rapport valeur/effort du chantier** (§15.4), et c'est pour ça qu'il est au J1 :
`urltestdata.json` est de la **donnée pure**, entièrement utilisable sans dépendance.

**Files:** Create `src/web/url/url.hpp`, `src/web/url/url.cpp`, `tools/vecteurs.py`,
`tests/vectors/url/whatwg.txt` · Test: `tests/test_web_url.cpp`

**Interfaces:**

```cpp
namespace sshos::web {

struct Url {
  std::string scheme, username, password, host, port, path, query, fragment;
  bool has_query = false, has_fragment = false;
  [[nodiscard]] std::string serialize() const;
};

// nullopt = l'entree n'est pas une URL valide. [[nodiscard]] : un resultat
// d'analyse ignore est une erreur de COMPILATION.
[[nodiscard]] std::optional<Url> parse_url(std::string_view input,
                                           const Url* base = nullptr);
}
```

**Le format des vecteurs, et pourquoi il n'est pas du JSON :** `tests/vectors/url/whatwg.txt`
est **plat et orienté ligne**. Un analyseur JSON serait une dépendance sous un autre nom.
`tools/vecteurs.py` convertit **hors ligne, une fois**, et inscrit le **SHA-256 amont et la
date** dans l'en-tête du fichier généré. ⚠️ Il n'est **jamais** lancé par la suite de tests.

⚠️ **Les deux adaptations du §15.7 mordent ici, et elles décident de l'ordre des étapes :**

1. **Le rouge des cas positifs ne prouve rien.** Une fonction vide échoue sur les 700
   vecteurs — c'est acquis d'avance. Ce qu'il faut constater rouge, c'est un vecteur
   **négatif** : écrire le cas d'entrée malformée, le voir échouer **parce que l'analyseur a
   accepté le malformé**, puis corriger.
2. **Un test piloté par fichier qui ne charge rien passe au vert avec zéro cas.** Mode de
   défaillance réel. Parade mécanique, **N en dur** :
   ```cpp
   REQUIRE(cases.size() >= 600);
   ```
   Résolution du chemin en two_labels temps — `$TERMOS_VECTORS_DIR` puis `__FILE__` — comme
   `test_golden.cpp`.

**Les cas :** `web_url_runs_the_whatwg_suite` (le gros), plus les cas nommés qui documentent
une décision : `web_url_rejects_a_scheme_it_does_not_know`,
`web_url_resolves_a_relative_reference_against_its_base`,
`web_url_normalises_dot_segments`, `web_url_percent_decodes_only_where_it_must`,
`web_url_refuses_a_host_with_a_forbidden_character`,
`web_url_file_urls_keep_their_empty_host`.

---

# Tâche 9 — `Loader` : asynchrone dès le J1, implémenté en synchrone

**Coût aujourd'hui : zéro. Coût plus tard : la réécriture de la boucle du moteur.** Une page
a trente sous-ressources ; un `fetch` bloquant qui rendrait un corps obligerait à tout
reprendre le jour où elles arrivent en parallèle (§14.3).

**Files:** Create `src/web/loader/loader.hpp`, `src/web/loader/loader.cpp` ·
Test: `tests/test_web_loader.cpp`

**Interfaces:**

```cpp
namespace sshos::web {

using RequestId = uint64_t;

struct Request { Url url; };

struct Response {
  RequestId id = 0;
  bool ok = false;
  std::string mime;      // « text/plain », « text/html »…
  std::string charset;
  std::string body;
  std::string error;     // rempli si !ok, et NOMME la raison
};

class Loader {
 public:
  [[nodiscard]] RequestId start(Request r);
  // Rend la prochaine reponse prete, ou nullopt. Interruptible.
  [[nodiscard]] std::optional<Response> poll(Interrupt& in);
  void cancel(RequestId id);
};
}
```

**L'aiguillage AVANT l'implémentation, et c'est le motif du §14.1 :** `start()` reconnaît
`file:` et `data:` ; **tout autre schéma rend une erreur NOMMÉE** (« schema non supporte :
https »), pas un silence. Le jour où `web/http` arrive, c'est **le changement d'une ligne** —
et ce changement d'une ligne *est* la preuve de l'appelant.

**Les cas, et ce que chacun prouve :**

| Cas | Ce qu'il prouve |
|---|---|
| `web_loader_reads_a_local_file` | Le chemin nominal |
| `web_loader_names_the_reason_a_scheme_is_not_supported` | Pas de silence sur `https:` — l'aiguillage existe et il parle |
| `web_loader_reports_a_missing_file_without_throwing` | Un fichier absent est une réponse, pas une exception |
| `web_loader_refuses_a_directory` | `open()` sur un répertoire réussit et `read()` échoue : le cas classique |
| `web_loader_decodes_a_base64_data_url` | `data:` complet |
| `web_loader_decodes_a_percent_encoded_data_url` | L'autre moitié de `data:`, celle qu'on oublie |
| `web_loader_rejects_a_data_url_over_the_ceiling` | Une borne, et elle est testée |
| `web_loader_cancel_makes_poll_forget_the_request` | `cancel()` a un appelant et un effet observable |
| `web_loader_poll_returns_nothing_when_nothing_was_started` | Le cas vide ne rend pas une réponse fantôme |
| `web_loader_stops_reading_a_huge_file_when_interrupted` | **La couture de la tâche 6, deuxième appelant réel** |
| `web_loader_guesses_text_plain_for_an_unknown_extension` | Le repli, et il est explicite |

⚠️ **`REQUIRE` fait un `return;` nu**, et ces cas ouvrent des fichiers : **gardes RAII
obligatoires** (`UnlinkGuard`, `EnvVarGuard`). Et une fixture ne nettoie pas seulement ce
qu'elle a créé — nettoyage par `nftw(…, FTW_DEPTH | FTW_PHYS)`. ⚠️ **`FTW_PHYS` n'est pas
une précaution** : sans lui `nftw` suit les liens symboliques.

---

# Tâche 9 bis — Le moteur charge, met en page et peint pour de vrai

> 🔴 **Cette tâche a été ajoutée après coup, par le balayage pré-vol du plan, et il faut
> dire pourquoi.** Les tâches 7, 8 et 9 livrent `PlainTextPage`, `parse_url` et `Loader` —
> et **aucune tâche ne les branchait**. Le moteur serait resté le bouchon de la tâche 3
> jusqu'à la fin du jalon, le critère n° 2 du §14.5 (« `file:///etc/os-release` s'affiche »)
> n'aurait pas pu passer, et la branche `Stop` serait restée vide.
>
> C'est **le défaut signature du projet, dans le plan écrit pour l'éviter** — vingt-cinquième
> occurrence, trouvée avant d'avoir coûté une ligne de code. C'est la meilleure démonstration
> possible qu'il ne faut pas sauter ce balayage.

**Ce que cette tâche livre :** `compose()` cesse de peindre une grille fixe. Le moteur
**analyse** l'URL, **charge**, **met en page** et **peint** — et `Stop` arrête tout ça.

**Files:**
- Modify: `src/web/renderer/renderer.hpp`, `src/web/renderer/renderer.cpp`
- Test: `tests/test_web_renderer.cpp` *(ajouts)*

**Interfaces:**
- Consumes: `web::Interrupt` (t. 6), `web::PlainTextPage` / `web::Page` (t. 7),
  `web::parse_url` (t. 8), `web::Loader` / `Request` / `Response` (t. 9).
- Produces : `RendererCore` gagne `[[nodiscard]] bool pump(int fd)` et un
  `std::deque<ToEngine> inbox_`.

---

- [ ] **Step 1 : séparer le décodage du traitement**

`RendererCore::feed()` fait aujourd'hui les deux d'un coup. Les séparer est **ce qui rend la
pompe d'interruption possible** :

```
feed()   : octets -> inbox_                 (decodage seul)
run()    : inbox_ -> sortie                 (traitement seul)
pump(fd) : lecture NON BLOQUANTE -> inbox_, rend vrai si un Stop y est entre
```

⚠️ **`pump()` ne traite RIEN**, il ne fait qu'alimenter `inbox_`. Un message lu pendant un
travail long doit être **traité après**, pas au milieu — traiter un `Navigate` depuis
l'intérieur d'une mise en page ferait bouger le document sous les pieds de celui qui le
parcourt. C'est la même raison qui fait que `Host::open_app()` attend le tour suivant.

- [ ] **Step 2 : la pompe et le drapeau, branchés**

Dans `run_renderer()` :

```cpp
  RendererCore core;
  Interrupt interrupt([&] { return core.pump(sock_fd); });
  core.set_interrupt(interrupt);
```

et dans `RendererCore::run()`, la branche qui était vide depuis la tâche 3 :

```cpp
                   [&](const Stop&) { interrupt_->request_stop(); },
```

**C'est le changement d'une ligne annoncé au §14.1, et ce changement d'une ligne *est* la
preuve de l'appelant.** Quatre autres tombent dans la même étape : `Interrupt` en gagne deux
(`Loader::poll`, `Page::layout`), `parse_url` un, `Loader::cancel` un.

- [ ] **Step 3 : le vrai `compose()`**

```
Navigate   -> parse_url(url, base) -> Loader::start(Request{url})   (ne bloque pas)
run()      -> Loader::poll(*interrupt_) -> Response -> PlainTextPage(body)
                                        -> page_->layout(cols, *interrupt_) -> dirty
compose()  -> page_->paint(grid, scroll_, rows)
Viewport   -> layout a nouveau (la largeur a change)
defilement -> scroll_ change, dirty, **AUCUN layout**
```

⚠️ **Le défilement ne relance JAMAIS la mise en page**, et c'est la propriété qui décide de
tout : repeindre depuis une liste d'affichage ≈ **50 µs**, une mise en page complète ≈
**1 ms**, le budget de trame est **33 ms**.

⚠️ **Une URL invalide, un fichier absent ou un schéma non supporté peignent une page qui le
DIT**, avec la raison nommée que porte `Response::error`. Jamais un écran vide : un écran
vide est indiscernable d'une page vide, et c'est le même argument que la bande de la tâche 5.

**Les cas, et ce que chacun prouve :**

| Cas | Ce qu'il prouve |
|---|---|
| `web_renderer_paints_the_contents_of_a_local_file` | **Le critère n° 2 du §14.5**, enfin atteignable |
| `web_renderer_rewraps_when_the_viewport_narrows` | Le critère n° 3 : `Viewport` → `layout` → grille |
| `web_renderer_scrolling_does_not_relayout` | Le compteur de `layout()` ne bouge pas après 100 défilements |
| `web_renderer_names_the_reason_a_url_could_not_be_loaded` | Fichier absent, schéma non supporté, URL invalide : trois raisons **nommées**, aucun écran vide |
| `web_renderer_stop_aborts_a_long_layout` | **`Stop` a un appelant**, et la couture de la tâche 6 aussi |
| `web_renderer_a_navigate_arriving_during_a_long_layout_is_handled_after_it` | `pump()` alimente, il ne traite pas — le document ne bouge pas sous les pieds de celui qui le parcourt |
| `web_renderer_scroll_is_clamped_to_the_document` | Défiler sous la fin ne peint pas du vide au hasard |
| `web_renderer_a_second_navigate_cancels_the_first` | Le chargement précédent est annulé, pas empilé — et `Loader::cancel()` gagne son appelant de **production** |

- [ ] **Step 4 : campagne de mutation, puis commit**

```bash
cp tools/mutation.py /var/tmp/camp_t9bis.py
# FILES = ["src/web/renderer/renderer.cpp"]
# FILTERS = ["web_renderer"]
DRY=1 python3 /var/tmp/camp_t9bis.py && python3 -u /var/tmp/camp_t9bis.py > /var/tmp/camp_t9bis.log
```

```bash
git add src/web/renderer tests/test_web_renderer.cpp
git commit -m "feat(navigateur): le moteur charge, met en page et peint -- et Stop arrete tout"
```

---

# Tâche 10 — La barre d'URL, souris d'abord

⚠️ **« La souris d'abord » est la règle du projet, et elle a déjà dû être redite une fois**
(jalon 7, livré au clavier ; l'utilisateur a demandé « **toutes** les fonctions au bouton
droit »). Le motif maison est **le menu au bouton droit avec les raccourcis affichés en
face**. Toute fonction du navigateur doit être atteignable **sans raccourci clavier**.

**Files:** Create `src/apps/browser/urlbar.hpp`, `src/apps/browser/urlbar.cpp` ·
Modify `src/apps/browser/browser.cpp` · Test: `tests/test_browser_urlbar.cpp`

**Interfaces:**

```cpp
namespace sshos {

// LA MEME DISCIPLINE QUE ErrorBand, pour la meme raison : layout() calcule
// UNE FOIS, draw() et hit() relisent la MEME geometrie memorisee.
class UrlBar {
 public:
  enum class Hit { None, Text, Back, Forward, Reload, Stop };

  void layout(Rect row);
  void draw(View v, std::string_view url, bool loading) const;
  [[nodiscard]] Hit hit(int x, int y) const;

  // La saisie EN PLACE, sur le modele de la case [*] de la barre d'onglets du
  // terminal : un clic sur le texte ouvre l'edition, elle prend toute la
  // largeur disponible, Entree valide, Echap annule.
  void begin_edit(std::string current);
  [[nodiscard]] bool editing() const;
  void on_key(const KeyEvent& k);
  [[nodiscard]] std::optional<std::string> take_submitted();
};
}
```

**Les gestes, dans l'ordre où ils comptent :**

| À la souris | Au clavier | Ce que ça fait |
|---|---|---|
| **Clic sur le texte de la barre** | `Ctrl+L` | Ouvre la saisie en place, texte présélectionné |
| **Clic sur `<`** | `Alt+←` | Reculer (au J1 : grisé, l'historique arrive au J7) |
| **Clic sur `>`** | `Alt+→` | Avancer |
| **Clic sur `↻`** | `F5` | Recharger |
| **Clic sur `×`** *(seulement pendant un chargement)* | `Échap` | Arrêter — `Interrupt::request_stop()` |
| **Bouton droit dans le viewport** | — | Le menu contextuel, **raccourcis affichés en face** |

⚠️ **ASCII assumé pour les glyphes de boutons si `!profile.utf8`** — repli complet. Et la
leçon du 19 août sur la barre d'onglets : `U+2699` est un **emoji**, rendu sur une ou deux
colonnes selon le terminal, et la barre se décalerait. **Vérifier `char_width` de chaque
glyphe retenu**, ou rester en ASCII.

**Les cas :** la propriété centrale est la même que pour `ErrorBand` —
`browser_urlbar_every_drawn_button_is_clickable_where_it_was_drawn`, en balayant **chaque
cellule** de chaque bouton. Plus : `..._opens_the_edit_on_a_click_in_the_text`,
`..._escape_cancels_without_navigating`, `..._enter_submits_once_and_only_once`,
`..._stop_is_absent_when_nothing_is_loading` (un bouton qui ne fait rien ne doit pas être
peint), `..._falls_back_to_ascii_without_utf8`,
`..._never_draws_a_button_outside_the_row`.

---

# Tâche 11 — Le moteur bloqué

> ✅ **Le decouplage dont cette tache depend est deja fait, a la tache 4.** `Status` ne
> passe plus par la porte du credit : il est emis sur changement seulement. Sans cela, la
> bande ci-dessous se serait declenchee sur un moteur sain qui attendait simplement un
> credit que l'`App` lui devait — le signal de vie gate derriere le mecanisme qui le retient.

**Le moteur A LE DROIT de bloquer** — c'est la décision 3.3, et c'est ce qui rend le DNS
possible. « Pas de trame depuis 10 s » n'est **pas** une anomalie. Ce qui l'est, c'est **ne
plus répondre aux gestes** : d'où `in_seq` croissant et son **écho** dans `Status`.

**Sans écho depuis 10 s** : bande `[Attendre] [Arreter]`. ⚠️ **JAMAIS de tuerie
automatique.**

**Files:** Modify `src/apps/browser/browser.{hpp,cpp}` · Create
`tools/verif_moteur_bloque.py` · Test: `tests/test_browser.cpp` *(ajouts)*

**Les cas, et ce que chacun prouve :**

| Cas | Ce qu'il prouve |
|---|---|
| `browser_stays_silent_while_the_engine_merely_works` | Dix secondes **sans trame** mais **avec** écho d'`in_seq` : aucune bande. C'est le cas qui empêche la bande d'être du harcèlement |
| `browser_shows_the_waiting_band_when_gestures_stop_being_echoed` | L'inverse : trames ou pas, un `in_seq` qui n'est plus renvoyé déclenche la bande |
| `browser_never_kills_a_blocked_engine_by_itself` | Le bouton `[Arreter]` est le **seul** chemin |
| `browser_waiting_band_disappears_when_the_echo_resumes` | Elle ne colle pas : un moteur qui repart efface sa bande |
| `browser_wakes_no_more_often_while_waiting_than_at_rest` | ⚠️ **La bande d'attente ne doit pas coûter un réveil périodique.** Le seuil se mesure sur l'horloge du démon **quand il tourne déjà**, jamais avec une minuterie neuve |

⚠️ Le dernier cas est celui qu'on oublie. Une bande « au bout de 10 s » se code
naturellement avec un réveil toutes les secondes — et le bureau ne tournerait plus jamais à
zéro jiffie. **Le critère 6 du §14.5 le mesure.**

`tools/verif_moteur_bloque.py` : un moteur qui accepte et ne répond jamais ; la bande vers
10 s, et **la cadence du bureau ne bouge pas**, mesurée par `jiffies()`.

---

# Tâche 12 — La mesure, les sondes, et le bilan du jalon

- [ ] **Step 1 : la mesure de bande passante — le chiffre que le §14.5 exige**

Ce n'est pas une décoration : le §11 de la spec a **mesuré** qu'une vignette de 40×12 coûte
**3,2 fois une page entière de texte**, et tout le jalon images en dépend. On établit donc
**maintenant**, sur du texte, le chiffre de référence auquel comparer.

```bash
python3 -u tools/mesure_bande_passante.py
```

Ce qu'elle doit imprimer, et consigner dans le bilan : **octets par trame** et **octets par
cellule** pour (a) un repeint complet d'une page de texte 100×36, (b) un défilement d'une
ligne, (c) une frappe dans la barre d'URL. **Attendu, d'après le §11 : de l'ordre de
1,63 o/cellule** sur le repeint complet. Un écart d'un facteur deux au-dessus est un défaut,
pas une variation.

- [ ] **Step 2 : `tools/verif_navigateur.py` — une sonde, toute la colonne vertébrale**

Démon neuf, **ouvrir le navigateur par un CLIC** dans le menu (pas au clavier : c'est la
règle du projet), `screen()` la trame, chercher le texte dans la **grille rejouée**.

⚠️ **Jamais dans le flux brut** : une trame n'a pas de retours à la ligne, elle **positionne
le curseur**. Chercher une chaîne dans les octets ne trouve rien — et le protocole étant
**différentiel**, un client déjà attaché ne reçoit que les cellules **modifiées**. Pour lire
l'état réel, **attacher un client neuf** : il reçoit un repeint complet.

- [ ] **Step 3 : `tools/verif_contrepression.py`**

Une page qui se repeint sans cesse ; l'`OutQueue` du client ne déborde **jamais** — ni
`Clean`, ni surtout `Dirty`.

- [ ] **Step 4 : les huit critères de fin, un par un (§14.5)**

- [ ] 1. `./build-release/termos` → `Ctrl+A` `Espace` → filtrer « nav » → une fenêtre **Navigateur**
- [ ] 2. `file:///etc/os-release` s'affiche, replié à la largeur
- [ ] 3. Redimensionner : le texte **se replie autrement** (prouve `Viewport` → moteur → grille)
- [ ] 4. `PgDn` et la molette défilent, **dans le moteur** (prouve l'aller-retour de l'entrée)
- [ ] 5. `ps --ppid <pid du démon>` montre un `termos --web-renderer` ; fermer la fenêtre le fait disparaître, et `ps -o stat` ne montre **aucun `Z`**
- [ ] 6. `kill -9` sur le moteur : « le moteur s'est arrete », `[Recharger]`, le bureau vit, et `jiffies()` montre que le démon **ne tourne pas à vide**
- [ ] 7. `./build-release/termos_tests web_` et `browser_` verts en **Release et sous ASan/UBSan**, 0 avertissement ; `couches.py --strict` sans candidat ; `balayage.py` sans **candidat NEUF** — voir l'avertissement ci-dessous
- [ ] 8. Une campagne `tools/mutation.py` sur les fichiers du jalon, chaque survivante devenue un cas ou une équivalence déclarée sur place

> ⚠️ **`balayage.py --strict` SORT DÉJÀ NON NUL SUR CE DÉPÔT, ET CE N'EST PAS UN DÉFAUT DE
> CE JALON.** Mesuré au commit `eb4674d`, avant la première ligne de `src/web/` : **18
> candidats, dont 14 à trancher à la main**. Ce sont les API de test qui ne portent pas le
> suffixe `_for_tests`, que le §9 bis de `REPRISE.md` recense et appelle « le travail qui
> reste sur ce point ». Exiger « sans candidat » était une **erreur de ce plan** : le
> critère n'a jamais été atteignable.
>
> **Le critère réel est : aucun candidat NEUF par rapport à l'état d'avant la tâche**, et il
> se mesure, il ne se suppose pas :
>
> ```bash
> git archive <commit d'avant> src tests | tar x -C /var/tmp/essai_bal
> python3 tools/balayage.py --racine /var/tmp/essai_bal | tail -1   # la reference
> python3 tools/balayage.py | tail -1                               # apres
> ```

- [ ] **Step 5 : la vérification qu'aucun outil de ce jalon ne ment**

⚠️ **Trois outils de vérification de ce projet ont été pris en défaut, chacun à son tour.
C'est le motif, pas l'accident.** Chacun des neufs doit donc être éprouvé **contre une
réponse connue** :

```bash
python3 tools/couches.py --essai       # doit sortir NON NUL et nommer l'arete
python3 tools/balayage.py --racine /var/tmp/essai   # contre un arbre d'avant un retrait connu
~/.local/bin/termos --status           # le pid du bureau AVANT chaque sonde
# … lancer la sonde …
~/.local/bin/termos --status           # MEME pid, sinon la sonde tue
```

- [ ] **Step 6 : écrire `docs/REPRISE-NAVIGATEUR.md` et le renvoi depuis `REPRISE.md`**

`REPRISE.md` fait déjà près de 1 900 lignes, et **ce chantier sera aussi gros que le projet
actuel** (§13). Le dossier du navigateur naît maintenant, pas quand il sera illisible.

Il doit porter, dès sa première version : les quatre décisions verrouillées en une ligne
chacune · les deux décisions du §17 et **ce qui les a tranchées** · la carte des modules ·
**les pièges de ce jalon** (le glob non récursif de `tests/`, l'absence de constructeur
global dans `src/web/`, `main.cpp` hors de `sshos_core`) · et le **bilan** ci-dessous.

- [ ] **Step 7 : le bilan du jalon**

À remplir en le mesurant, jamais en le citant :

```
Taches : 14
Cas ajoutes : ___        (grep -ch '^TEST(' tests/*.cpp | awk '{s+=$1} END {print s}')
Mutations jouees : ___   morteres : ___   survivantes devenues des cas : ___
Equivalences declarees sur place : ___    Mutations invalides (-Werror) : ___
Bande passante, repeint 100x36 : ___ o/trame, ___ o/cellule
Suite : ___ s en Release, ___ s sous ASan/UBSan
```

⚠️ **Aucun compte de tests n'est écrit nulle part dans le code, les scripts ou la CI.** Le
critère est « zéro échec ». Ce dossier a déjà menti trois fois sur des totaux.

---

# Ce qui reste ouvert à la fin du J1, et qu'il faut dire

| Point | Pourquoi il n'est pas fait |
|---|---|
| **Le bac à sable seccomp-BPF** (§7) | ~150 lignes de BPF écrites à la main, jamais `libseccomp`. C'est **la mesure la plus rentable pour une pile crypto maison** — elle transforme une corruption mémoire exploitée en mort de processus — mais il n'y a **pas encore de crypto**. Conséquence architecturale à ne pas oublier : si `openat` est interdit après l'armement, **pas de cache disque en v1**. Et un test doit **prouver que le filtre est armé** (tenter un appel interdit, attendre `SIGSYS`), sans quoi le filtre est du code sans appelant |
| **`tools/atteignabilite.py`** (§15.2) | Attend le premier satellite : tant que `src/web/` ne porte qu'un chemin, `balayage.py` et `couches.py` suffisent. ⚠️ Quand il arrivera : **lier `termos`, JAMAIS `termos_tests`** — lier le binaire de test garde tout vivant, ce qui est précisément l'illusion qui a caché vingt-quatre défauts |
| **Les onglets** (`kMaxRenderers = 8`, un moteur par fenêtre) | Le protocole porte `TabId` depuis la tâche 1 ; l'`App` n'en gère qu'un. J7 |
| **La sélection de texte** (§17.2, tranchée « oui ») | Exige la liste d'affichage du J4. ⚠️ Ce qui doit être honoré **dès le J4** est la correspondance cellule → nœud ; le transport OSC 52 vient après |
| **`Page::text_in_range()` et `Page::source_at()` sans appelant de production** | **Orphelines déclarées**, tâche 7 : rien ne copie de texte au J1. Elles existent parce qu'elles forcent la mise en page à conserver les offsets source, ce qui ne se reconstitue pas après coup — et leurs tests prouvent la correspondance, pas son usage. Leur premier appelant arrive au J4. ⚠️ **Ne pas les retirer en croyant nettoyer** : ce sont elles qui tiennent la structure de données |
| **La barre de défilement** | Une colonne à droite, curseur et gouttière **réutilisant `gauge_bar()`** — c'est le seul usage de `█`/`░` du projet et son en-tête dit pourquoi il ne doit pas y en avoir un second. Le glisser du curseur marchera **parce que le mode 1002 délivre les mouvements bouton enfoncé** |

---

## Auto-revue de ce plan

**Couverture de la spec.** Les §6 (protocole), §7 (lancement et mort), §14 (le jalon 1 en
détail) et §15 (vérification) sont couverts tâche par tâche. Les §8 à §12 (unités, frontière
glyphe/demi-bloc, pipeline image, coût du diffeur, entrées) appartiennent aux jalons 4 et 6
et **ne sont pas de ce plan** — le §14.4 le dit explicitement pour `render/width.*` et
`render/diff.cpp`, qui ne doivent bouger qu'**après** `tests/test_diff_roundtrip.cpp`.

**Cohérence des types, vérifiée après coup et corrigée :**
- `WireRun::count` compte des **répétitions du glyphe**, pas des colonnes — la borne du
  décodeur est `char_width(ch) * count`. La première rédaction bornait sur le compte nu, ce
  qui aurait laissé une rangée de glyphes pleine chasse déborder de la grille qu'elle
  déclare.
- `EngineProc::ok()` ne parle **pas** du pid : le lanceur injecté des tests rend un
  socketpair sans processus derrière, ce qui est légitime, et c'est le pid — pas l'état
  général — qu'on teste avant `watch_child()`.
- `RendererCore` est **pure** (ni descripteur, ni horloge) et `run_renderer` est une boucle
  qui ne décide de rien : c'est le seul code du moteur qu'aucun test unitaire ne peut
  atteindre, et **deux défauts de redémarrage se sont déjà cachés exactement dans ce
  genre d'endroit**.

**Deux passes de relecture ont modifié ce plan, et il faut le dire ici** plutôt que de
laisser croire qu'il est sorti juste du premier jet :

1. Le **balayage pré-vol** (avant la tâche 0) a retiré un `WebApp::announce_viewport()` qui
   déréférençait un pointeur nul, a fait passer `content_rect()` d'une `View` à une `Size`
   pour qu'une **seule** fonction calcule la géométrie de la zone de contenu, a donné à
   `Interrupt` le `request_stop()` qui lui manquait, et a **ajouté la tâche 9 bis** — sans
   laquelle `Page`, `parse_url` et `Loader` seraient nés sans appelant.
2. La **revue de la tâche 0** a retiré `ByteReader::pos()` (aucun appelant, et aucun prévu),
   ajouté `[[nodiscard]]` à `ok()`, et fait apparaître que les blocs de code de ce plan sont
   écrits **sans accents** — d'où la première ligne des contraintes globales.
