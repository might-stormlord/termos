# termos — Jalon 2 du navigateur : l'arbre, et une page qui se lit

**Date :** 23 août 2026
**Statut :** conception validée, prête pour la planification d'implémentation
**Spec de référence :** `docs/superpowers/specs/2026-08-21-navigateur-design.md` (document maître)
**Socle :** jalon 1 du navigateur livré, branche `main` au commit `dc186ff`, **1 579 cas de test** au vert
**Gabarit :** `docs/superpowers/specs/2026-08-11-jalon-2-wm-design.md`, désigné nommément au §13 du maître

---

## 1. Objet

Le document maître décrit la carte des modules (§5), la thèse « JavaScript dès la première
ligne du DOM » (§3.4), la feuille de route (§13) et la stratégie de vérification (§15). Ces
sections sont validées et **ne sont pas rouvertes ici**. Ce document fait quatre choses :

1. fixer le **périmètre exact** du jalon 2, y compris son propre hors-périmètre — le §16 du
   maître ne parle que de réseau et de crypto et **ne dit pas un mot du HTML ni du DOM** ;
2. spécifier les **interfaces nouvelles** que le maître ne détaille pas : le point de
   suspension du tokeniseur, l'API de mutation du DOM, la marque de saleté, le protocole
   d'objet hôte, la liste d'affichage ;
3. nommer le **point de branchement** — `apply_response()` construit aujourd'hui toujours une
   `PlainTextPage` — et le **défaut du jalon 1** qu'il faut corriger avant d'y toucher ;
4. arrêter la **stratégie de test** et l'**ordre de construction**.

Tout ce qui n'est pas contredit ici reste régi par le document maître. En cas de désaccord
entre les deux, c'est le document maître qui fait foi, et la divergence est un défaut de ce
document à corriger.

Le corps technique de ce jalon vient d'une conception séparée des quatre coutures — trois
propositions indépendantes, neuf jugements adversariaux, une synthèse arbitrée contre le code
réel. Les signatures C++ ci-dessous en sont reprises **telles quelles**, sauf aux quatre
endroits où la relecture du dépôt les a trouvées fausses ; ces quatre endroits sont nommés au
§19.

### Sortie visible attendue

Le §13 du maître la formule ainsi : **« un `.html` local *se lit* : titres, paragraphes,
listes. Tokeniseur fuzzé. »** Concrètement, à la fin du jalon on ouvre le Navigateur,
on tape `file:///chemin/page.html`, et on obtient un document mis en forme : des titres
en gras, des paragraphes repliés, des listes à puces, des citations en retrait, un filet
pour `<hr>`, du gras et de l'italique en ligne — et **des liens soulignés qu'on suit au
clic**, avec la résolution relative, le défilement de fragment et les boutons `<` `>` du
chrome qui marchent enfin. La barre de titre affiche le `<title>` de la page à la place de
la constante « Navigateur ».

**Ce qu'il n'y a toujours pas, et il faut le dire à l'ouverture du jalon, pas à sa clôture**
(§13 du maître, *« à dire avant, pas après »*) : **aucune couleur, aucune image, aucune
feuille de style, aucun script exécuté**. Une page réelle du web ouverte au J2 s'affichera
comme un long document en noir et blanc, sans mise en page. C'est le mode lecture, et c'est
la contrepartie annoncée : il n'est pas jetable — il reste le repli pour `text/plain`, la
base de l'arbre d'accessibilité, et le rendu quand la mise en page du J4 rendra les armes.

---

## 2. Périmètre

### Dans le jalon

| Domaine | Contenu |
|---|---|
| `web/text` | `Encoding`, `Decoder` reprenable, reniflage (BOM, `<meta charset>`, paramètre `data:`), UTF-8 + windows-1252 |
| `web/html` | `InputStream` (point d'insertion, compaction), tokeniseur WHATWG suspendable, table des références nommées, `TreeBuilder` pragmatique, `HtmlParser` |
| `web/dom` | `NodeId` à génération, `Document` en arène, `Mutation` (la porte unique), la marque de saleté monotone, `HostObject` / `DomHost` |
| `web/paint` | `DisplayList`, `Segment`, `Block`, `ReadingModeBuilder` |
| `web/engine` | `halt.hpp` (neuf), `make_page()`, `HtmlPage`, `Page::link_at()` |
| `web/loader` | l'écrivain manquant de `Response::charset` |
| `web/renderer` | le correctif de reprise de mise en page, la branche `Press` de `MouseIn`, l'historique par onglet, le `<title>` réel |
| `web/wire` | deux messages : `HistoryBack`, `HistoryForward` |
| `tools/` | `atteignabilite.py` (créé ici), `couches.py` étendu |

### Hors du jalon, assumé

- **Tout CSS** (J4) : le mode lecture associe un style à un **élément**, jamais à un style
  calculé. — **Tout réseau** (J5a) : `file:` et `data:` seuls, comme au J1. — **Toute image**
  (J6) : `<img>` est analysé, inséré dans l'arbre, et ne peint rien. — **La sélection** (J4 au
  plus tôt, §17.2 du maître) : `text_in_range()` / `source_at()` reçoivent une implémentation,
  pas un appelant.
- **Tout JavaScript** (J3), et il faut être précis : pas de `web/js`, pas de `web/bind`, et
  **aucun type de moteur JS écrit** — ni `js::Value`, ni `js::Interp`, ni `js::Marker`. Les
  écrire aujourd'hui, ce serait deviner trois fois (valeur boxée ou NaN-boxing, chaînes
  internées ou non, marquage ou comptage) sans aucun appelant pour corriger la devinette. Le
  détail complet de ce qui manque, et de qui le rattrape, est au **§14**.

### Les sept décisions de l'utilisateur, prises pendant cette conception

Elles sont **acquises**, et elles se lisent avec leur raison, jamais seulement avec leur
contenu.

| # | Décision | Raison |
|---|---|---|
| 1 | **Tokeniseur WHATWG complet, fuzzé, suspendable ; construction d'arbre PRAGMATIQUE** — jeu d'éléments courant plus récupération d'erreur simple, sans les 23 modes d'insertion ni l'algorithme d'adoption | Le tokeniseur est la **frontière d'octets non fiables** et le point de réentrance du J3 : il doit être juste, et il doit l'être avant qu'un script puisse écrire dedans. L'exotisme de la construction d'arbre, lui, sert les pages réelles **mal formées** — que le J2 ne charge pas. Reporté au J5a, à l'arrivée du vrai web |
| 2 | **Mode lecture = DOM → liste d'affichage nommée → peinture.** `text_in_range()` / `source_at()` lisent **la liste**, jamais la grille | Le §12 du maître impose déjà que la liste soit **conservée** après la peinture ; les deux orphelines du J1 y trouvent enfin leur foyer. Et au J4 la mise en page produira une liste **plus riche** dans le même type, au lieu d'imposer une réécriture |
| 3 | **UTF-8 + windows-1252** (dont l'étiquette `iso-8859-1`, **imposée par la norme HTML**). Les ~40 tables d'index héritées deviennent un **satellite déclaré** | « UTF-8 seul » ne serait pas minimal, il serait **faux** : la norme mappe explicitement `iso-8859-1` et `us-ascii` sur windows-1252, et une page qui déclare l'un des trois est une page ordinaire, pas un cas exotique |
| 4 | **h1-h6, p, ul/ol/li, blockquote, pre, hr, br, em/strong/code, et `a[href]` activable AU CLIC**, avec résolution relative et historique | Le chrome `< > ⟲` et `parse_url(entrée, base)` **existent depuis le J1** : c'est du branchement, pas de la construction. Ça fait passer le jalon de « un fichier s'affiche » à « on navigue dans des pages locales », et ça suit **la souris d'abord** |
| 5 | **Le J2 suspend RÉELLEMENT sur `<script>`**, bien qu'aucun script ne s'exécute avant le J3 | C'est ce qui rend l'oracle d'insertion **écrivable** : un test suspend, injecte des octets au point d'insertion, reprend, et vérifie le flux. La couture passe de « sans appelant » à « exercée et discriminante » |
| 6 | **Les trois états `CdataSection*` sont COUPÉS**, et la spec le déclare avec sa raison | Ils ne sont atteignables **que** depuis du contenu étranger (SVG/MathML), absent du J2 : la norme n'y entre que si « le nœud courant ajusté est dans un espace de noms étranger », condition qu'un constructeur d'arbre sans SVG ne peut jamais produire. Le fuzzing ne les couvrirait **jamais**. Le tokeniseur est donc « complet **sauf** ces trois états », et cette spec l'écrit ainsi plutôt que de laisser croire à une conformité totale |
| 7 | **Pas d'horodatage par nœud** (`Document::last_modified()`) | La marque monotone **par document** suffit au J2 et au J3. Le granulaire coûterait 8 octets par nœud, soit **jusqu'à 8 Mio au plafond `kMaxNodes`**, pour un consommateur — l'invalidation par nœud — qui n'arrive qu'au J4 |

### Décisions de périmètre prises pendant cette conception

| Question | Décision | Raison |
|---|---|---|
| `web/dom` et `web/html` dans le même jalon ? | **Oui** | Le constructeur d'arbre n'a **littéralement pas d'autre verbe** que `Mutation`. Livrer le DOM seul, ce serait dessiner sa surface publique contre les besoins d'un appelant qui n'existe pas ; livrer l'analyseur seul, ce serait lui donner une porte de sortie à inventer |
| Le protocole d'objet hôte au J2, alors que JS arrive au J3 ? | **Oui** | C'est **l'orpheline assumée du jalon**, nommée en toutes lettres au §13 du maître, et la raison même pour laquelle *JS passe avant CSS*. La différer, c'est concevoir la surface du DOM contre les seuls besoins du constructeur d'arbre — qui n'a besoin d'**aucun** des trois verbes — et laisser le J3 la redessiner de zéro, en redessinant `Document` avec |
| Un moteur d'expressions minimal pour donner un appelant à `HostObject` ? | **Non** | Un interprète bâclé écrit pour fabriquer un appelant est pire qu'une orpheline déclarée : il fige des choix de représentation de valeur que le vrai `web/js` devra défaire. L'appelant du J2 est le **croisement d'exhaustivité** (O5), pas un faux moteur |
| Router le clic sur `a[href]` par `get_property(node, "href")`, pour fabriquer un appelant au pont ? | **Non** | Le gestionnaire de clic est du C++ et appelle `doc.attr(n, "href")` directement. Passer par le pont serait de la **cérémonie**, et un appelant de cérémonie ne prouve rien — §9 bis de `REPRISE.md`, défaut n° 10 : *« un test qui appelle la méthode lui-même ne teste jamais son appelant »* |
| Les tableaux (`<table>`) au J2 ? | **Non** | Un tableau sans mise en page en colonnes n'est pas un tableau, c'est une liste de cellules concaténées — pire que de ne rien afficher, parce que ça se lit comme un texte faux. Jalon 4, avec `web/layout` |
| `web/layout` créé au J2 pour y loger le mode lecture ? | **Non** — il vit dans `web/paint` | La conception des coutures le plaçait dans `src/web/layout/reading_mode.hpp`. Créer `web/layout` avec un seul fichier **préempte le module du J4** et invite à confondre le mode lecture avec le modèle de boîtes. Le mode lecture est un **producteur de liste d'affichage** ; la liste d'affichage est `web/paint`. Au J4, `web/layout` naît avec le modèle de boîtes et produit la **même** `DisplayList` |
| Un canal de rapport des erreurs d'analyse ? | **Non, définitivement** | Le tokeniseur implémente **chaque récupération** de la norme ; il n'en **rapporte** aucune. Un `std::vector<ParseError>` non borné dans le corps chaud serait à la fois de la surface morte **et** un défaut de ressource sur une page hostile. C'est ce que « WHATWG complet » veut dire ici, et l'en-tête du tokeniseur doit l'écrire noir sur blanc |

---

## 3. Ce que le jalon 1 fournit, ce qui manque

| Acquis au jalon 1 | Manquant, à écrire ici |
|---|---|
| `Page` (`layout`/`paint`/`height`/`text_in_range`/`source_at`), `PlainTextPage` | `HtmlPage`, et une virtuelle de plus : `link_at()` |
| `SourcePos { size_t offset }` (`page.hpp:16`), figé | `dom::SourceSpan { size_t begin, end }`, et la conversion, qui appartient à `web/engine` |
| `Interrupt` (`poll`/`stopped`/`request_stop`/`reset`), `kPollInterval = 256` | `Halt` — la **moitié manquante** du contrat : `Interrupt` dit « arrête-toi », rien ne disait « je me suis arrêté » |
| `Loader` (`start`/`poll`/`cancel`), `file:` et `data:`, `Response{mime, charset, body, error}` | Un **lecteur** pour `resp.mime` et un **écrivain** pour `resp.charset` : aucun des deux n'existe dans tout le dépôt |
| `parse_url(entrée, base)`, `Url::serialize()`, résolution relative | Un lecteur pour `Url::fragment` / `Url::has_fragment` (`url.hpp:15,26`) — aucun aujourd'hui, vérifié |
| `web/wire` : `ToEngine` à huit variantes, `Grid`, `Status`, plafonds recalculés | `HistoryBack`, `HistoryForward` — et **rien d'autre** |
| `MouseIn{action, button, x, y, mods}` (`wire.hpp:55-56`) | La branche `Press` : `renderer.cpp:365-391` ne traite **que la molette** |
| `sshos::Style`, `attr::Bold/Dim/Italic/Underline/Reverse` (`render/cell.hpp:47-68`) | Rien — `paint::Segment` porte `sshos::Style` **tel quel**, jamais un second type |
| `apps/browser` : chrome, barre d'URL, boutons `< > ⟲`, menu contextuel | Les **trois sites morts** de l'historique (`browser.cpp:363`, `:458-462`, `:552-554`) |
| `tools/couches.py` (4 arêtes interdites, `--essai`, `--racine`) | Les arêtes des cinq modules neufs, et une table d'**en-têtes autorisés par arête** |
| `tools/balayage.py` | **`tools/atteignabilite.py`, qui n'existe pas** — vérifié |

Rien n'existe dans `src/web/text/`, `src/web/html/`, `src/web/dom/`, `src/web/paint/` : ces
répertoires sont créés par ce jalon.

### 3.1 Le défaut du jalon 1 à corriger avant toute chose

```
web/renderer/renderer.cpp:436   st.page->layout(st.cols, *interrupt_);
web/renderer/renderer.cpp:441   clamp_scroll(st);
web/renderer/renderer.cpp:442   st.needs_layout = false;      // <-- INCONDITIONNEL
```

**Vérifié ligne à ligne au commit `dc186ff`.** `Page::layout()` rend `void`
(`page.hpp:46`) : une mise en page **interrompue** par un `Stop` est donc traitée comme
**terminée**, le document reste à moitié replié, et **aucun chemin ne peut le finir** —
`needs_layout` ne redevient vrai qu'à un changement de **largeur** (`renderer.cpp:322`) ou à
un nouveau chargement. Un utilisateur qui appuie sur Échap pendant la mise en page d'un gros
fichier garde un document tronqué jusqu'à ce qu'il redimensionne sa fenêtre.

Ce n'est pas un oubli d'écriture, c'est une **valeur de retour absente** : le canal n'existait
pas. Il est ouvert au §5.1.

> ⚠️ La note de reprise qui a préparé ce jalon situait cette ligne à `renderer.cpp:441`.
> **C'est 442** ; 441 est `clamp_scroll(st)`. La conception des coutures, elle, citait
> `:436` puis `:442`, et elle avait raison. Recompté ici, à la main, sur le fichier.

### 3.2 La contradiction de datation, et son ordre de correction

**Quatre commentaires du jalon 1 annoncent le document HTML « au J4 »**, alors que le §13 du
maître le place au **J2**. Vérifiés un par un, et ce sont exactement quatre — les deux autres
occurrences de « jalon 4 » sous `src/apps/browser/` parlent du jalon 4 **du bureau**, sans
rapport :

| Fichier:ligne | Texte à corriger |
|---|---|
| `src/web/engine/page.hpp:18` | « Le contrat que toute page rendra : celle-ci, puis le document HTML au J4. » |
| `src/web/engine/page.hpp:119` | « Le futur document HTML (J4) partagera l'interface Page mais pas cette classe. » |
| `src/web/renderer/renderer.hpp:52` | « `PlainTextPage` aujourd'hui, le document HTML au J4 » |
| `src/web/loader/loader.cpp:108` | « rien au-delà du texte brut ne se rend encore au jalon 1 (le document HTML arrive au jalon 4…) » |

**La spec ordonne leur correction à la tâche 1**, avec le reste du correctif de `Halt` — pas
plus tard, et pas « au passage » : un commentaire faux sur la datation d'un jalon est
exactement ce qui envoie un lecteur neuf chercher `HtmlPage` dans le mauvais jalon. Les trois
premiers deviennent « le document HTML au J2 » ; le quatrième perd sa clause entière, puisque
la table `guess_mime_from_extension` connaît **déjà** `.html → text/html`
(`loader.cpp:117-118`) et qu'elle a désormais un lecteur.

---

## 4. Architecture

### 4.1 Arborescence ajoutée

```
src/web/text/    encoding      Encoding, encoding_from_label, label_of
                 decoder       Decoder reprenable, U+FFFD sur mal formé
                 sniff         BOM, <meta charset> dans les 1024 premiers octets
src/web/dom/     node          NodeId{index,gen}, NodeKind, Attr, SourceSpan
                 write_outcome WriteOutcome -- en-tête FEUILLE, voir §4.2
                 document      l'arène, la marque monotone, AUCUNE méthode publique non-const
                 mutation      LA PORTE UNIQUE d'écriture
                 host          HostValue, HostStatus, HostObject, DomHost
src/web/html/    input_stream  le tampon plat, le point d'insertion, la compaction
                 entities      2 231 références nommées, inline constexpr, dichotomie
                 tokenizer     les 77 états, ContentMode, Yield
                 tree_builder  jeu d'éléments courant, récupération d'erreur simple
                 parser        HtmlParser : pump / resume_after_script / document_write
src/web/paint/   display_list  Segment, RowLine, Block, DisplayList
                 reading_mode  ReadingModeBuilder : DOM + largeur -> liste d'affichage
src/web/engine/  halt          Halt{Done, Stopped} -- en-tête FEUILLE
                 make_page     le lecteur de resp.mime
                 html_page     HtmlPage : la boucle d'analyse, la peinture, les liens
```

### 4.2 La règle de couches, et les deux cycles qu'aucun outil ne cherche

L'ordre du §5 du maître, augmenté des cinq arrivants. `→` se lit « a le droit d'inclure » :

```
web/text     ->  (rien de web/)                 <- feuille : octets -> UTF-8
web/url      ->  (rien de web/)                 <- feuille, déjà vraie au J1
web/dom      ->  web/url SEUL                   <- Document::base_url() rend un Url&
web/wire     ->  (rien de web/) + render, common
web/engine/{interrupt,halt}  ->  (rien)         <- deux feuilles, nommables partout
web/html     ->  web/dom, web/text, {interrupt.hpp, halt.hpp}
web/paint    ->  web/dom, {interrupt.hpp, halt.hpp}, render
web/loader   ->  web/url, web/text, {interrupt.hpp}
web/engine   ->  web/{text,dom,html,paint,loader,url,wire}
web/renderer ->  tout web/
apps/browser ->  web/wire + web/url SEULS       <- jamais le moteur (T12)
```

`couches.py` compare des **répertoires**. Deux cycles d'en-têtes sont à portée de main dans ce
jalon et **aucun outil ne les signalera**, parce qu'ils passent par des arêtes autorisées.
Ils sont donc écrits ici comme des règles nommées :

> **R-C1 — `web/dom`, `web/html` et `web/paint` n'incluent de `web/engine` QUE
> `interrupt.hpp` et `halt.hpp`, jamais `page.hpp`.** `page.hpp` inclut `web/wire/wire.hpp`
> (vérifié : `grep -n wire.hpp src/web/engine/page.hpp`) : l'inclure depuis `web/dom` traînerait **le protocole du fil dans
> l'arbre**, et `web/engine` (`HtmlPage`) revient en sens inverse. `interrupt.hpp` et
> `halt.hpp`, eux, n'incluent **rien** de `web/` — ce sont des feuilles, et `web/loader` s'en
> sert déjà ainsi (`loader.hpp:9`), précédent accepté au J1.
>
> **R-C2 — aucun type de `web/engine` n'apparaît dans une signature de `web/dom` ni de
> `web/paint`.** En particulier `SourcePos` (`page.hpp:16`) : ces deux modules portent des
> décalages en `size_t` nus — `dom::SourceSpan{begin, end}`, `Segment::col_source` — et c'est
> **`web/engine` qui convertit**, dans `HtmlPage`, en un seul endroit.

Ces deux règles s'écrivent dans `couches.py` sous la forme d'une table d'**en-têtes autorisés
par arête**, et non plus seulement de répertoires ; `--essai` doit fabriquer une violation de
R-C1 — un `#include "web/engine/page.hpp"` dans un fichier de `web/dom` — et prouver qu'elle
ressort. C'est la discipline déjà établie pour cet outil : *un outil de vérification qu'on
n'éprouve pas dérive ; `balayage.py` a menti deux fois.*

**Et le cas qui a failli créer l'arête interdite lui-même.** La conception des coutures écrit,
dans `web/dom/host.hpp` :

```cpp
using WriteHook = std::function<html::WriteOutcome(std::string_view)>;   // <-- REFUSÉ
```

sous un commentaire qui affirme que le `std::function` existe « exactement parce que `web/dom`
n'a pas le droit de connaître `web/html` ». **Nommer `html::WriteOutcome` EST connaître
`web/html`** : il faut son en-tête, ou une déclaration d'énumération opaque dont le
commentaire ne dit rien. L'arête serait créée par la ligne même qui prétend l'éviter, et
`couches.py` la rejetterait à la première exécution. Correction, et elle ne coûte rien :

```cpp
// src/web/dom/write_outcome.hpp -- EN-TÊTE FEUILLE, il n'inclut que <cstdint>.
// TROIS ISSUES, PAS UN `bool`. document.write hors analyse implique un
// document.open() -- jeter le document et repartir -- et un booléen ne peut
// pas l'exprimer. Le type de RETOUR est justement ce qu'on ne peut pas changer
// après coup sans toucher chaque liaison écrite d'ici là ; il coûte zéro
// aujourd'hui.
//
// ⚠️ IL VIT DANS web/dom ET NON DANS web/html, ET C'EST LA RÈGLE DE COUCHES QUI
// LE DÉCIDE : DomHost::WriteHook le nomme dans sa signature, et web/dom -> web/html
// est une arête INTERDITE (couches.py). L'inverse -- web/html -> web/dom -- est
// autorisée et déjà empruntée par TreeBuilder, donc input_stream.hpp et parser.hpp
// l'incluent sans rien coûter.
namespace sshos::web::dom {
enum class WriteOutcome : uint8_t {
  Written,           // inséré au point d'insertion
  NoInsertionPoint,  // hors analyse -> document.open() implicite (J3)
  Quota,             // kMaxWrittenBytes franchi -> ignoré
};
}  // namespace sshos::web::dom
```

### 4.3 Ce que `couches.py` gagne, et ce qu'il savait déjà

⚠️ **Vérifié avant d'être écrit** : `couche()` (`tools/couches.py:63-78`) dérive déjà
`web/text`, `web/dom`, `web/html` et `web/paint` **mécaniquement** — elle rend `"web/" +
parts[1]` pour n'importe quel chemin sous `src/web/`. Dire que l'outil « ne connaît pas
`web/text` » serait faux. Ce qui manque, c'est qu'**aucune arête de `INTERDIT` ne nomme les
modules neufs** : le jeu contient exactement quatre paires (`web/js → web/dom`,
`web/dom → web/html`, `apps/browser → web/engine`, `apps/browser → daemon`) et le J2 en ajoute
onze :

```python
INTERDIT |= {
    # web/text est une FEUILLE : elle transforme des octets en UTF-8 et ne
    # connaît ni arbre, ni analyseur, ni protocole. Sa position dans l'ordre
    # est la plus basse de tout src/web/.
    ("web/text", "web/dom"), ("web/text", "web/html"), ("web/text", "web/paint"),
    ("web/text", "web/engine"), ("web/text", "web/loader"), ("web/text", "web/wire"),
    ("web/text", "web/url"),
    # L'arbre ne connaît ni le peintre, ni le chargeur : la peinture LIT le DOM,
    # le DOM ne sait pas qu'on le peint.
    ("web/dom", "web/paint"), ("web/dom", "web/loader"),
    # Le peintre ne connaît pas l'analyseur : il lit un arbre, pas un flux.
    ("web/paint", "web/html"),
    # Et l'analyseur ne connaît pas le peintre.
    ("web/html", "web/paint"),
}
```

Plus une famille que le J1 n'avait pas besoin de fermer et que le J2 rend pertinente : **aucun
module de `src/web/` autre que `web/renderer` n'inclut `daemon/`**. L'exemption nommée
`("web/renderer", "daemon")` — le `Journal` du moteur — reste la seule, et elle reste
visible. C'est ce qui interdit mécaniquement à `HtmlPage` de journaliser (§7.6).

### 4.4 Espaces de noms

`sshos::web::{text, dom, html, paint}` ; `sshos::web` reste la couche
`wire`/`url`/`loader`/`engine`/`renderer`. La raison est une **collision réelle**, pas un goût :
`Token`, `Node`, `Attribute`, `Segment`, `Decoder` sont exactement les noms que quatre modules
du J2 voudraient, et `Decoder` existe **déjà deux fois** — `sshos::Decoder`
(`common/proto.hpp`) et `ToEngineDecoder`/`FromEngineDecoder` (`web/wire/wire.hpp`) — alors que
`web/text` en veut un troisième.

⚠️ **Et l'argument qui circulait pour les justifier était faux** : « `Row` existe déjà, donc il
y aurait collision ». `PlainTextPage::Row` est un type **privé imbriqué** (`page.hpp:139`) : il
ne peut pas entrer en collision avec un `sshos::web::paint::RowLine`, ni avec quoi que ce soit.
Les sous-espaces de noms restent justes ; c'est leur justification qui est refaite ici.

`sshos::Style` (`render/cell.hpp:63`) est utilisé **tel quel** par `paint::Segment`, jamais
redéfini — un second type de style serait la duplication silencieuse que ce projet punit.

### 4.5 La thèse : la suspension se fait en RENDANT LA MAIN, jamais en appelant

> Le tokeniseur n'appelle jamais le constructeur d'arbre ; le constructeur d'arbre n'appelle
> jamais de script ; `pump()` n'est **jamais réentrée**.

Pendant qu'un script tournera (J3), les seuls objets qu'il touchera sont `InputStream` (des
octets) et `Document` via `Mutation` (des nœuds) — **jamais l'analyseur**. `document.write`
devient alors un problème de **données**, pas de **pile d'appels**.

C'est la thèse qui a survécu à l'attaque la plus hostile des neuf jugements : imbrication,
`unconsume()` à la frontière d'une suspension, `</scr` + `ipt>` à cheval sur deux tranches,
écriture après `close()`, deux scripts successifs — rien n'a cassé dans le tokeniseur.

### 4.6 Le théorème de stabilité des décalages

> Toute `SourceSpan` déjà remise au DOM ou à la liste d'affichage désigne un octet de
> `[0, pos_)` ; toute insertion se fait à un indice `>= pos_`. **Une insertion ne déplace donc
> jamais un octet déjà référencé.**

C'est ce théorème, et lui seul, qui autorise un **tampon plat** et permet à
`SourcePos { size_t offset }` — figé au J1, consommé par `text_in_range()` et `source_at()` —
de survivre à `document.write` sans devenir une paire (segment, décalage). Une corde aurait
obligé à réécrire `SourcePos`, donc `Page`, donc `renderer.cpp`, donc la sélection du J4.

---

## 5. Le point de branchement

### 5.1 `Halt` — la moitié manquante du contrat d'interruption

```cpp
// src/web/engine/halt.hpp -- POSÉ À CÔTÉ D'interrupt.hpp, ET POUR LA MÊME
// RAISON : Interrupt dit « arrête-toi », Halt dit « je me suis arrêté ». Les
// deux moitiés du même contrat, et il n'en existait qu'une au J1.
//
// ⚠️ CET EN-TÊTE EST UNE FEUILLE : il n'inclut RIEN de web/. C'est ce qui
// permet à web/dom, web/html et web/paint de le nommer sans traîner
// web/wire derrière eux (règle R-C1, §4.2).
#pragma once
#include <cstdint>

namespace sshos::web {

// ⚠️ CE TYPE EXISTE PARCE QUE `Page::layout()` RENDAIT `void`. RendererCore
// posait `st.needs_layout = false` INCONDITIONNELLEMENT après l'appel
// (web/renderer/renderer.cpp:442) : une mise en page interrompue par un
// « Stop » était traitée comme TERMINÉE, et le document restait à moitié
// replié pour toujours, sans qu'aucun chemin ne puisse le finir. Ce n'est
// pas un oubli d'écriture, c'est une valeur de retour absente.
//
// DEUX VALEURS, PAS TROIS. Un tri-état {Clean, Needed, Abandoned} a été écrit
// puis retiré : `Abandoned` et `Clean` auraient eu exactement la même règle de
// sortie, donc aucun consommateur ne les aurait distingués -- un énumérateur
// sans producteur observable, la faute même que ce jalon existe pour fermer.
enum class Halt : uint8_t {
  Done,     // allé jusqu'au bout : le résultat est COMPLET
  Stopped,  // Interrupt::stopped() est devenu vrai : le résultat est PARTIEL
};

}  // namespace sshos::web
```

`src/web/engine/page.hpp`, une ligne change :

```cpp
  [[nodiscard]] virtual Halt layout(uint16_t cols, Interrupt& in) = 0;
```

`[[nodiscard]]` n'est pas décoratif : **une valeur de retour ignorée est indiscernable d'une
valeur de retour absente**, et c'est exactement ainsi que le défaut s'était perdu. Elle ne doit
jamais être `(void)`-ée, y compris dans les **37 sites `layout(` de `tests/test_web_page.cpp`**
(recomptés : 37), qui deviennent autant d'assertions.

`PlainTextPage::layout()` rend `Halt::Stopped` sur ses **deux** sorties d'interruption et
`Halt::Done` sinon. ⚠️ **Deux, et pas cinq** : `page.cpp:282` et `page.cpp:296`. Les cinq autres
consultations de `stopped()` (`:112`, `:155`, `:189`, `:195`, `:230`) sont des `break` à
l'intérieur de `wrap_line()`, qui rend `void` et dont les sorties sont rattrapées par le
`if (in.stopped()) return;` de `:296`. Vérifié en délimitant les deux fonctions
(`wrap_line` : `page.cpp:85-248`, `layout` : `page.cpp:250-302`).

### 5.2 `make_page()` — le lecteur de `resp.mime`, et l'écrivain de `resp.charset`

```cpp
// src/web/engine/make_page.hpp
//
// LE POINT DE BRANCHEMENT DU J2, ET LE SEUL. `apply_response()`
// (web/renderer/renderer.cpp:219-229) construit aujourd'hui TOUJOURS une
// PlainTextPage (l. 224) et IGNORE `resp.mime`, qui n'avait AUCUN lecteur dans
// tout le dépôt -- écrit à loader.cpp:229 et :264, lu nulle part.
// C'est ce changement-là, et lui seul, qui donne un appelant de production à
// TOUT le reste du jalon.
//
// ⚠️ LA BASE EST UN ARGUMENT, PAS UN CHAMP DE `Response`. La conception écrivait
// `HtmlPage(resp.body, resp.charset, resp.final_url)` : `Response` N'A PAS de
// `final_url` (vérifié, loader.hpp:27-34 -- id, ok, mime, charset, body, error).
// Il n'y a d'ailleurs aucune redirection au J2. La base vient donc de l'appelant,
// qui la tient déjà : `TabState::current_url` (renderer.hpp:79). Au J5a, quand une
// redirection fera diverger l'URL demandée de l'URL finale, c'est `Response` qui
// gagnera `final_url` et `apply_response()` qui le passera ICI -- l'argument est
// déjà en place, et c'est tout l'intérêt de ne pas l'avoir pris dans le corps.
//
//   « text/html » -> HtmlPage(resp.body, resp.charset, base)
//   tout le reste -> PlainTextPage(resp.body)
//
// Le type de média est comparé SANS SES PARAMÈTRES et SANS CASSE : load_data_url()
// met tout l'en-tête dans `mime` (loader.cpp:264), donc
// `data:text/html;charset=utf-8,...` arrive comme « text/html;charset=utf-8 ».
[[nodiscard]] std::unique_ptr<Page> make_page(const Response& resp, const Url& base);
```

**L'écrivain manquant de `Response::charset`**, dans `web/loader` :

- `load_file()` — le **BOM seul** (`text::bom()`, `web/text/sniff.hpp`). Le chargeur
  n'analyse pas de HTML : chercher un `<meta charset>` ici créerait l'arête
  `web/loader → web/html`, qui n'a aucune raison d'exister. Le `<meta>` est reniflé plus
  haut, dans `HtmlPage`.
- `load_data_url()` — le paramètre `;charset=` de l'en-tête, **retiré de `mime` et déposé dans
  `charset`**, validé par `text::encoding_from_label()`. Un paramètre inconnu est ignoré, pas
  refusé : le corps reste servi.

⚠️ **Vérifié avant d'être écrit** : aucun cas existant de `tests/test_web_loader.cpp` n'assère
un `mime` porteur de paramètres — les quatre assertions sur `mime` (`:119`, `:189`, `:202`,
`:425`) valent `"text/html"` ou `"text/plain"` nus. Le découpage ne déplace donc **aucun** cas
du J1 ; il en ajoute.

### 5.3 Le correctif de `run()`, et sa trace de terminaison

```cpp
// web/renderer/renderer.cpp:436-444, dans la passe de mise en page de run().
        interrupt_->reset();                        // inchangé, l. 435
        const Halt h = st.page->layout(st.cols, *interrupt_);
        clamp_scroll(st);
        st.needs_layout = (h != Halt::Done);        // <-- REMPLACE `= false`
        st.dirty = true;
        une_mise_en_page = true;                    // DANS LES DEUX CAS
```

> **⚠️ TRACE DE TERMINAISON, À NE PAS RE-DÉRIVER.** `une_mise_en_page = true` sur `Stopped`
> renvoie au sommet de `for(;;)`. Un `Stop` pompé pendant la mise en page a été **empilé dans
> `inbox_`** par `pump()` (`renderer.cpp:242`) **en plus** d'avoir armé le drapeau : le sommet
> de boucle le traite d'abord (`request_stop()`), puis la passe de mise en page fait
> `interrupt_->reset()` (`:435`) **avant** l'appel. La seconde tentative va donc au bout et
> `needs_layout` retombe à faux. **Il n'y a pas de rond, il y a une reprise.**
>
> Et c'est ce qui **impose** la reprise incrémentale du §10.2 : la seconde tentative doit
> REPRENDRE, pas RECOMMENCER, sans quoi un démon félon qui envoie des `Stop` en rafale
> empêcherait tout progrès. Avec la reprise, chaque `Stop` ne coûte qu'un tour et le document
> avance.

⚠️ **L'affirmation inverse a été soutenue pendant la conception** — « `needs_layout = true` sur
interruption ferait boucler `run()` à l'infini », d'où un tri-état `LayoutPhase`. Elle est
**fausse**, et la séquence ci-dessus a été tracée dans le fichier : le tri-état est retiré,
`Halt` à deux valeurs suffit.

---

## 6. Les encodages — `web/text`

```cpp
// src/web/text/encoding.hpp
namespace sshos::web::text {

// DEUX ENCODAGES, ET C'EST UNE DÉCISION DE L'UTILISATEUR (décision 3).
// « UTF-8 seul » ne serait pas MINIMAL, il serait FAUX : la norme Encoding
// mappe explicitement les étiquettes `iso-8859-1`, `latin1`, `us-ascii` et
// `ascii` sur windows-1252, et une page qui déclare l'une des quatre est une
// page ORDINAIRE. Les ~40 tables d'index héritées (Shift_JIS, EUC-JP, Big5,
// GBK, EUC-KR, les KOI8, les ISO-8859-*) sont un SATELLITE DÉCLARÉ : de la
// donnée pure, convertie hors ligne par tools/vecteurs.py, exigible au J5a.
enum class Encoding : uint8_t { Utf8, Windows1252 };

// Les étiquettes de la norme, insensibles à la casse et aux blancs de bord.
// ⚠️ TABLE `inline constexpr`, JAMAIS une std::map construite au chargement :
// CMakeLists.txt:17 globe src/**/*.cpp en RÉCURSIF dans sshos_core, donc tout
// constructeur global non trivial écrit sous src/web/ s'exécute DANS LE DÉMON,
// à chaque démarrage du bureau, y compris quand aucun navigateur n'est ouvert.
[[nodiscard]] std::optional<Encoding> encoding_from_label(std::string_view label);

// LE NOM CANONIQUE. Son appelant de production : le Loader, qui écrit
// `resp.charset` (§5.2) -- Response::charset porte une CHAÎNE, pas un Encoding,
// parce que web/loader n'a aucune raison de connaître l'énumération de web/text
// au-delà de ce seul appel.
[[nodiscard]] std::string_view label_of(Encoding e);
}
```

```cpp
// src/web/text/decoder.hpp
// REPRENABLE, ET C'EST OBLIGATOIRE, PAS UN LUXE : HtmlPage alimente l'analyseur
// par TRANCHES de kFeedSlice octets (§7.6), et une séquence UTF-8 de trois
// octets tombe à cheval sur une frontière de tranche dès la première page
// accentuée. Un décodeur sans état la rendrait U+FFFD U+FFFD -- silencieusement,
// et seulement sur certaines découpes, donc de façon irreproductible.
class Decoder {
 public:
  explicit Decoder(Encoding e);
  [[nodiscard]] Encoding encoding() const;

  // Décode ce qu'il peut, GARDE la séquence incomplète de fin pour le prochain
  // appel. Une séquence MAL FORMÉE devient U+FFFD, jamais un refus : une page à
  // demi lisible bat une page absente. Windows-1252 ne peut pas échouer.
  [[nodiscard]] std::string decode(std::string_view bytes);

  // VIDE la séquence incomplète restante en U+FFFD. APPELANT DE PRODUCTION :
  // HtmlPage::layout(), juste avant HtmlParser::close() (§7.6).
  [[nodiscard]] std::string finish();
};
```

```cpp
// src/web/text/sniff.hpp
// LE PRÉ-BALAYAGE, BORNÉ. 1024 octets : la valeur de la norme, et elle borne
// aussi le coût du REDÉMARRAGE d'encodage (§8.4) -- au-delà, un <meta charset>
// tardif coûte une reconstruction complète de l'arbre, ce qui est le prix juste
// pour une page qui ment sur son propre encodage.
inline constexpr size_t kSniffBytes = 1024;

// Le BOM SEUL, sans regarder le balisage. C'est ce que web/loader appelle.
[[nodiscard]] std::optional<Encoding> bom(std::string_view head);

// Ordre de décision, et il est celui de la norme :
//   1. BOM  ->  gagne toujours, MÊME contre un <meta charset> contraire
//   2. l'étiquette du transport (`resp.charset` : paramètre data:, ou le BOM)
//   3. <meta charset=…> ou <meta http-equiv content-type> dans les kSniffBytes
//   4. le défaut
[[nodiscard]] Encoding decide(std::string_view head, std::string_view transport_label);
```

**Le défaut est UTF-8, et c'est une déviation déclarée.** La norme fait dépendre l'encodage par
défaut de la locale (`fr` → windows-1252). Ce moteur choisit **UTF-8** : un fichier `.html`
local sans déclaration, écrit en 2026, est UTF-8 bien plus souvent que windows-1252, et
décoder de l'UTF-8 comme du windows-1252 produit du mojibake sur **chaque caractère accentué**
— dans un projet dont les commentaires sont en français accentué, ce mode d'échec se verrait
tous les jours. Windows-1252 reste atteignable **par déclaration**, ce qui est le cas qu'il
sert. Déviation écrite ici pour ne pas être redécouverte comme un défaut de conformité.

**Le redémarrage d'encodage — c'est le `document.open()` du J2.** Quand un `<meta charset>`
apparaît **au-delà** de `kSniffBytes` et contredit l'encodage courant, la norme impose de
recommencer :

```cpp
if (const auto e = parser_.tree_builder().discovered_encoding();
    e && *e != dec_.encoding() && !restarted_) {
  mut_.clear_children(doc_.root());   // -> Mutation::remove(), en boucle
  restart_with(*e);                   // redécode les octets BRUTS conservés
  restarted_ = true;                  // ⚠️ UNE SEULE FOIS PAR DOCUMENT
}
```

⚠️ **`restarted_` n'est pas de la prudence, c'est une borne de terminaison** : une page qui
porte deux `<meta charset>` contradictoires au-delà du pré-balayage ferait osciller le moteur
entre deux encodages **indéfiniment**, et `Interrupt` ne peut pas couper une boucle qui
progresse. Le second redémarrage est **ignoré**, et l'en-tête doit le dire.

Ce redémarrage donne au passage leurs appelants de production à **quatre membres** qui
seraient restés éteints jusqu'au J3 : `Mutation::remove()`, `Mutation::clear_children()`,
`Document::alive()` et `TreeBuilder::revalidate_open_elements()`.

---

## 7. L'analyse HTML — `web/html`

### 7.1 `InputStream` — le tampon plat et le point d'insertion

```cpp
// src/web/html/input_stream.hpp
namespace sshos::web::html {

// LE FLUX D'ENTRÉE DU TOKENISEUR, ET LE SEUL ÉTAT QUE CELUI-CI EN GARDE :
// UN `size_t`. Jamais un pointeur, jamais un itérateur, jamais un
// string_view -- c'est CETTE contrainte, et elle seule, qui rend
// document.write() possible au J3 sans réécrire les 77 états.
//
// ⚠️ CE FLUX EST DÉJÀ DÉCODÉ (web/text). Une étendue source désigne un décalage
// dans le texte UTF-8 DÉCODÉ, pas dans les octets du réseau. Sur une page
// windows-1252 les deux diffèrent, et c'est le flux décodé qui fait foi, parce
// que c'est lui que text_in_range() doit rendre à l'utilisateur.
//
// ⚠️ IL EST LA SOURCE DE VÉRITÉ UNIQUE DES DÉCALAGES, ET IL SURVIT À LA LISTE
// D'AFFICHAGE. HtmlPage n'en garde AUCUNE seconde copie du texte décodé.
class InputStream {
 public:
  // AJOUTE DES OCTETS À LA FIN. Porte du Loader au J2, du réseau au J5a.
  void append(std::string_view utf8);

  // AJOUTE DES OCTETS AU POINT D'INSERTION -- devant tout ce qui n'est pas
  // encore consommé, derrière tout ce qui l'est. LA PORTE DE document.write().
  //
  // ⚠️ LE POINT D'INSERTION AVANCE DE utf8.size() APRÈS L'ÉCRITURE. C'est la
  // sémantique WHATWG (« insérer juste AVANT le point d'insertion »), et elle
  // se rate SILENCIEUSEMENT si on insère bêtement à pos_ :
  // write("<b>"); write("gras") sortirait alors « gras<b> ». DEUX des trois
  // conceptions indépendantes ont fait exactement cette faute.
  // Cas : web_html_input_stream_two_writes_come_out_in_order
  [[nodiscard]] dom::WriteOutcome write_at_insertion_point(std::string_view utf8);

  // OUVRE / FERME LE POINT D'INSERTION.
  // ⚠️ C'EST UNE PILE, PAS UNE CASE. Le WHATWG exige de SAUVER et RESTAURER le
  // point d'insertion autour de l'exécution d'un script (« let the old
  // insertion point have the same value as the current insertion point ») : un
  // document.write imbriqué a besoin de la pile. Une std::optional unique perd
  // le point du script englobant, et le write suivant atterrit au mauvais
  // endroit -- en silence.
  void push_insertion_point();   // = pos()
  void pop_insertion_point();
  [[nodiscard]] bool has_insertion_point() const;

  void close();                            // plus rien ne viendra
  [[nodiscard]] bool closed() const;

  [[nodiscard]] int next();                // consomme un octet, -1 si épuisé

  // REGARDE k OCTETS DEVANT SANS CONSOMMER.
  // ⚠️ -1 NE VEUT PAS DIRE « fin du document » : il faut lire closed() pour
  // trancher. Un tokeniseur qui ne le fait pas ÉCHOUE TOUTE COMPARAISON
  // MULTI-OCTETS À UNE FRONTIÈRE DE TRANCHE (`<!DOCTYPE`, `<!--`,
  // `</scr`+`ipt>`) -- LE défaut classique d'un tokeniseur reprenable,
  // invisible au J2 si le corps arrivait d'un bloc, et attrapé par le seul
  // oracle O1.
  [[nodiscard]] int peek(size_t k = 0) const;

  void unconsume(size_t n = 1);            // « reconsume in state X »
  [[nodiscard]] size_t pos() const;        // décalage DOCUMENT du prochain octet

  // LA BORNE DE document.write(), symétrique de Loader::kMaxFileBytes.
  // ⚠️ VALEUR PROVISOIRE, NON MESURÉE, ET DÉCLARÉE TELLE : elle borne un coût
  // en O(queue non consommée) par écriture. À MESURER AU J3 avec le protocole
  // de kMaxFileBytes -- dix passes, minimum ET maximum rapportés SÉPARÉMENT --
  // avant d'être citée comme un fait. Le premier relevé de kMaxFileBytes avait
  // gravé « 230,0 ms » comme un fait alors que c'était du bruit.
  static constexpr size_t kMaxWrittenBytes = 8u * 1024u * 1024u;

 private:
  // LA PORTE PRIVÉE UNIQUE DES DEUX INSERTIONS.
  // LE THÉORÈME : `at >= pos_` TOUJOURS. Aucun octet déjà consommé ne bouge,
  // donc aucune étendue source déjà remise au DOM ou à la liste d'affichage ne
  // devient fausse.
  // Cas : web_html_input_stream_an_insertion_never_moves_a_consumed_byte
  void insert_at(size_t at, std::string_view utf8);

  // COMPACTION au-delà de kCompactAt : buf_.erase(0, pos_).
  // ⚠️ TROIS CHOSES DOIVENT ÊTRE REBASÉES, PAS UNE. `pos_` (c'est LE défaut
  // connu de FrameReader::compact(), common/framing.cpp:24 et :43), MAIS AUSSI
  // `base_` -- pour que pos() continue de rendre un décalage DOCUMENT -- ET
  // chaque entrée de insertion_points_. Oublier la troisième est le même défaut
  // une couche plus bas, et il ne se voit qu'avec une insertion NON VIDE vivante
  // au moment de la compaction : c'est pourquoi l'oracle O2 abaisse kCompactAt
  // sous test.
  static constexpr size_t kCompactAt = 64u * 1024u;

  std::string buf_;
  size_t pos_ = 0;                          // curseur DANS buf_
  size_t base_ = 0;                         // décalage document de buf_[0]
  size_t written_ = 0;
  std::vector<size_t> insertion_points_;    // indices DANS buf_
  bool closed_ = false;
};
}  // namespace sshos::web::html
```

### 7.2 Le tokeniseur

```cpp
// src/web/html/tokenizer.hpp
namespace sshos::web::html {

struct Attribute { std::string name, value; };   // nom minuscule, dédupliqué

// TOUT JETON PORTE SON ÉTENDUE SOURCE [offset, end), EN OCTETS DU FLUX DÉCODÉ.
// Ce n'est pas de la décoration : c'est l'oracle de partition (O3), et c'est ce
// que la liste d'affichage recopie.
struct DoctypeToken   { std::string name, public_id, system_id;
                        bool has_name = false, has_public_id = false, has_system_id = false;
                        bool force_quirks = false; size_t offset = 0, end = 0; };
struct StartTagToken  { std::string name; std::vector<Attribute> attrs;
                        bool self_closing = false; size_t offset = 0, end = 0; };
struct EndTagToken    { std::string name; size_t offset = 0, end = 0; };
struct CommentToken   { std::string data; size_t offset = 0, end = 0; };

// UN POINT DE CODE PAR JETON, comme le dit le WHATWG, JAMAIS une plage. Une
// plage rendrait le flux SENSIBLE AU DÉCOUPAGE des append() et tuerait l'oracle
// d'ordonnancement, qui est le plus précieux des cinq. La fusion en nœuds Text
// appartient au constructeur d'arbre (Mutation::append_data).
struct CharacterToken { char32_t ch = 0; size_t offset = 0, end = 0; };
struct EofToken       { size_t offset = 0, end = 0; };

// ⚠️ LES JETONS POSSÈDENT LEURS CHAÎNES (std::string), JAMAIS un string_view
// dans buf_ : append() réalloue et compact() déplace. C'est le prix explicite
// de la réentrance, payé une fois ici plutôt que débogué au J3 sous ASan.
using Token = std::variant<DoctypeToken, StartTagToken, EndTagToken,
                           CommentToken, CharacterToken, EofToken>;

// LES CINQ MODES DE CONTENU que le CONSTRUCTEUR D'ARBRE impose au tokeniseur
// (« switch the tokenizer to the RAWTEXT state »). Le tokeniseur ne connaît PAS
// la liste des éléments concernés.
enum class ContentMode : uint8_t { Data, Rcdata, Rawtext, ScriptData, Plaintext };

// LES ÉTATS DE LA SECTION *Tokenization* DE LA NORME, NOMMÉS UN PAR UN, dans un
// MEMBRE `uint8_t` -- JAMAIS une position dans une fonction récursive. C'est
// cette phrase-là qui EST la suspendabilité : tout ce que le tokeniseur sait vit
// dans les membres de cette classe, rien ne vit dans la pile d'appel.
//
// ⚠️ QUATRE-VINGTS DANS LA NORME, SOIXANTE-DIX-SEPT ICI. Les trois états
// CdataSection, CdataSectionBracket et CdataSectionEnd sont COUPÉS (décision 6
// de l'utilisateur). La norme n'y entre QUE si « le nœud courant ajusté est dans
// un espace de noms étranger » : sans SVG ni MathML, la condition est
// inatteignable, `<![CDATA[` devient un commentaire bogué -- ce qui est le
// comportement CORRECT -- et aucun fuzzing ne les couvrirait jamais. Ils
// reviennent AVEC le contenu étranger, au J5a. Ce tokeniseur est donc « WHATWG
// complet SAUF ces trois états », et cette phrase doit rester ici : sans elle,
// le fichier laisse croire à une conformité totale.
enum class TokState : uint8_t { Data, TagOpen, EndTagOpen, TagName, /* … */
                                NamedCharacterReference, AmbiguousAmpersand,
                                NumericCharacterReferenceEnd };

// POURQUOI next() A RENDU LA MAIN. enum class + -Wswitch -Werror : ajouter une
// raison sans la traiter chez l'appelant ne compile pas.
//
// QUATRE VALEURS, ET PAS CINQ : un `Suspended` a été écrit puis RETIRÉ. Dans une
// machine à TIRER, c'est l'APPELANT qui cesse de tirer ; une valeur « je me suis
// suspendu » n'aurait aucun producteur, ni au J2 ni au J3. C'est le défaut
// signature au format énumération, et -Wswitch en aurait fait une branche morte
// permanente chez CHAQUE appelant.
enum class Yield : uint8_t {
  Token,        // `out` porte un jeton ; rappeler next() tout de suite
  NeedInput,    // flux épuisé et PAS clos ; append() puis rappeler
  Interrupted,  // Interrupt::stopped() ; L'ÉTAT RESTE REPRENABLE, TEL QUEL
  Done,         // l'EofToken a été rendu ; next() rendra Done à jamais
};

class Tokenizer {
 public:
  explicit Tokenizer(InputStream& in);

  // TIRE LE PROCHAIN JETON.
  //
  // ⚠️ `Interrupt` EST CONSULTÉE UNE FOIS PAR OCTET CONSOMMÉ, EN UN SEUL
  // ENDROIT -- pas une fois par JETON ÉMIS. Trois familles d'états peuvent
  // avaler 8 Mio sans produire un seul jeton (RAWTEXT/ScriptData, Comment,
  // BogusComment) ; un poll() par jeton ne les couvrirait pas du tout.
  // Interrupt::poll() ne consulte qu'un passage sur kPollInterval (= 256), donc
  // le grain de l'octet est GRATUIT -- c'est la transposition exacte du grain du
  // GLYPHE de wrap_line() (page.cpp, ruling T7-R3 du J1).
  [[nodiscard]] Yield next(Token& out, Interrupt& in);

  // POSÉS PAR LE CONSTRUCTEUR D'ARBRE, jamais devinés ici -- c'est le WHATWG qui
  // l'exige. APPELANTS DE PRODUCTION AU J2 : TreeBuilder bascule en Rawtext sur
  // <style>/<xmp>, Rcdata sur <title>/<textarea>, ScriptData sur <script>,
  // Plaintext sur <plaintext>.
  void set_content_mode(ContentMode m, std::string_view appropriate_end_tag);

  // ⚠️ SUFFIXÉ `_for_tests` PARCE QU'IL N'A AUCUN AUTRE LECTEUR, et la
  // convention du dépôt est massive (une trentaine d'occurrences distinctes,
  // dont layout_count_for_tests). Le second passage de balayage.py signale une
  // API `_for_tests` que plus aucun test n'appelle ; un `state()` nu aurait
  // échappé aux DEUX passages, comme vt::Parser::state() y échappe aujourd'hui.
  [[nodiscard]] TokState state_for_tests() const;

 private:
  InputStream& in_;
  TokState state_ = TokState::Data;
  TokState return_state_ = TokState::Data;   // références de caractères
  ContentMode mode_ = ContentMode::Data;
  std::string appropriate_end_tag_;
  std::string temp_;                          // le « temporary buffer » de la norme
  std::optional<Token> current_;              // LE JETON PARTIEL, entre deux appels
  size_t token_offset_ = 0;
  char32_t char_ref_code_ = 0;
};
}  // namespace sshos::web::html
```

### 7.3 Les références de caractères nommées

```cpp
// src/web/html/entities.hpp
// LES 2 231 RÉFÉRENCES NOMMÉES de la norme (le compte de `entities.json`).
// ⚠️ `inline constexpr std::array<Entry, 2231>` de string_view, TRIÉE À LA
// COMPILATION, plus une recherche dichotomique. JAMAIS une std::map construite
// au chargement : CMakeLists.txt:17 globe src/**/*.cpp en RÉCURSIF dans
// sshos_core, donc tout constructeur global non trivial écrit ici s'exécute dans
// LE DÉMON, à chaque démarrage du bureau, y compris quand aucun navigateur n'est
// ouvert. Vérifiable : nm libsshos_core.a | grep _GLOBAL__sub_I_ | grep web
//
// ⚠️ ET LA TABLE EST DE LA DONNÉE, PAS DE L'IMPLÉMENTATION (§15.4 du maître) :
// tools/vecteurs.py la convertit HORS LIGNE, une fois, depuis entities.json, et
// inscrit le SHA-256 amont et la date en tête du fichier généré. Le littéral
// tient : la sonde du §4 du maître a prouvé qu'un littéral de 70 000 caractères
// passe sous -Wpedantic -Werror.
//
// LA RÈGLE DU PLUS LONG PRÉFIXE, ET SON PIÈGE : `&notit;` rend « ¬it; »
// (la référence `&not` sans point-virgule gagne), et c'est la norme. Un
// tokeniseur qui exige le point-virgule casse des pages réelles ; un tokeniseur
// qui l'ignore casse `&lang;` vs `&lang`. Cas : les deux.
```

### 7.4 Le constructeur d'arbre

```cpp
// src/web/html/tree_builder.hpp
namespace sshos::web::html {

struct PendingScript {
  dom::NodeId element;   // le <script> DÉJÀ inséré dans l'arbre
  std::string text;      // son contenu textuel
  std::string src;       // l'attribut src ; TOUJOURS VIDE au J2 (voir §15.1, n° 10)
  size_t offset = 0;
};

class TreeBuilder {
 public:
  // ⚠️ IL REÇOIT UNE `Mutation`, PAS UN `Document`. C'est ce qui rend
  // « web/dom ne connaît pas web/html » STRUCTUREL : le constructeur d'arbre n'a
  // littéralement pas d'autre verbe à sa disposition que ceux que JavaScript
  // aura au J3.
  TreeBuilder(dom::Mutation& mut, dom::NodeId document_root);

  enum class Action : uint8_t {
    Continue,          // rien de particulier
    SwitchTokenizer,   // lire requested_mode() / requested_end_tag()
    RunScript,         // LE POINT DE SUSPENSION : lire pending_script()
    Stop,              // </html> traité
  };

  [[nodiscard]] Action accept(const Token& t);

  [[nodiscard]] ContentMode requested_mode() const;
  [[nodiscard]] std::string_view requested_end_tag() const;
  [[nodiscard]] const PendingScript& pending_script() const;

  // REVALIDE LA PILE D'ÉLÉMENTS OUVERTS : dépile les poignées mortes jusqu'au
  // premier nœud vivant.
  //
  // APPELANT DE PRODUCTION AU J2 : HtmlParser::resume_after_script(), et le
  // redémarrage d'encodage (§6).
  // ⚠️ ET SA BRANCHE DISCRIMINANTE (dépiler un nœud MORT) N'A PAS DE PRODUCTEUR
  // AU J2 : seul un script peut retirer un élément que la pile tient encore. Dit
  // ici plutôt que passé sous silence -- la méthode EST appelée, sa branche
  // intéressante ne l'est pas, et seuls les cas la couvrent. Sans elle au J3, un
  // script qui fait document.write ET parentNode.removeChild(this) insère la
  // suite du document sous un nœud DÉTACHÉ, silencieusement.
  void revalidate_open_elements();

  // <meta charset> découvert au-delà du pré-balayage de kSniffBytes (§6).
  [[nodiscard]] std::optional<text::Encoding> discovered_encoding() const;

 private:
  dom::Mutation& mut_;
  dom::NodeId root_;
  std::vector<dom::NodeId> open_;
  PendingScript pending_;
  // PAS DE 23 MODES D'INSERTION, PAS D'ALGORITHME D'ADOPTION, PAS DE LISTE
  // D'ÉLÉMENTS DE MISE EN FORME ACTIFS, PAS DE FOSTER PARENTING (décision 1 de
  // l'utilisateur). Ce qu'il y a à la place est écrit au §7.4 de la spec du J2.
};
```

**La récupération d'erreur simple, en entier** — c'est le contrat, et il tient en six règles :

1. **`<html>`, `<head>`, `<body>` sont synthétisés** s'ils manquent, dans cet ordre, dès le
   premier jeton qui l'exige. C'est ce qui donne à `Document::head()` et `Document::body()`
   une valeur **toujours** définie, et donc au mode lecture un point de départ.
2. **Les éléments vides** (`area base br col embed hr img input link meta param source track
   wbr`) n'ouvrent jamais : ils sont insérés et refermés dans le même jeton, et leur `/` final
   est ignoré.
3. **Auto-fermetures** : un `<li>` ferme un `<li>` ouvert ; un `<p>` ferme un `<p>` ouvert ;
   un `<h1>`..`<h6>` ferme un titre ouvert ; `</p>` sans `<p>` ouvert **crée un `<p>` vide**,
   comme la norme.
4. **Balise fermante sans ouvrante correspondante** : **jetée sans bruit**. Balise fermante qui
   correspond à un élément plus bas dans la pile : on dépile jusqu'à lui **inclus**.
5. **Élément inconnu** : inséré comme élément générique ; ses enfants s'imbriquent normalement.
   Le mode lecture le traite comme un conteneur transparent (§10.3).
6. **EOF** : tout est dépilé ; aucun nœud n'est jeté.

**Ce que cette liste n'inclut pas, et il faut le lire comme une promesse non tenue :** un
`<b>` mal imbriqué dans un `<i>` sortira mal imbriqué ; un `<td>` hors table sortira où il
tombe. **C'est exactement ce que l'algorithme d'adoption et le foster parenting existent pour
réparer, et ils arrivent au J5a** (§14.2). Le J2 ne charge pas de vraies pages : le coût est nul
aujourd'hui, et le `TreeBuilder` est écrit pour être **remplacé, pas étendu** — il ne parle au
DOM que par `Mutation` et au tokeniseur que par `set_content_mode()`. **Si cette réécriture
touche `Document`, `Mutation`, `InputStream` ou `HostObject`, c'est que la couture 2 était
mauvaise.**

### 7.5 Le pilote

```cpp
// src/web/html/parser.hpp
namespace sshos::web::html {

// ⚠️ QUATRE VALEURS, ET DEUX D'ENTRE ELLES N'ONT AUCUN RAPPORT :
//   - `AwaitingScript` est une SUSPENSION SÉMANTIQUE. L'analyseur ne peut PAS
//     continuer, quel que soit le temps qu'on lui donne : les octets suivants
//     n'existent pas encore, un script doit les produire.
//   - `Interrupted` est un ABANDON DE COURTOISIE. Il POURRAIT continuer ; on lui
//     demande de rendre la main. Le moteur A LE DROIT DE BLOQUER (§3.3 du
//     maître) : ce n'est JAMAIS un budget de trame qui le produit, seulement
//     Interrupt::stopped().
// Les deux vivent dans la même énumération précisément pour qu'un lecteur ne
// puisse pas les confondre sans le voir.
enum class ParseStatus : uint8_t { Done, NeedInput, AwaitingScript, Interrupted };

class HtmlParser {
 public:
  HtmlParser(dom::Mutation& mut, dom::NodeId document_root);

  void append(std::string_view utf8);
  void close();

  // AVANCE AUTANT QUE POSSIBLE : tire des jetons, les donne au constructeur
  // d'arbre, jusqu'à l'une des quatre issues.
  //
  // ⚠️ `pump()` N'EST JAMAIS RÉENTRÉE. Un script s'exécute APRÈS son retour,
  // jamais depuis l'intérieur. C'est ce qui fait de document.write un problème
  // de DONNÉES et non de PILE D'APPELS. Appelée pendant suspended(), elle rend
  // AwaitingScript SANS CONSOMMER UN OCTET et incrémente
  // reentry_refusals_for_tests() : un resume_after_script() oublié devient
  // VISIBLE au lieu d'être un gel silencieux.
  // Cas : web_html_parser_refuses_to_pump_while_suspended
  [[nodiscard]] ParseStatus pump(Interrupt& in);

  [[nodiscard]] const PendingScript& pending_script() const;  // après AwaitingScript

  // REPREND APRÈS L'EXÉCUTION : dépile le point d'insertion, revalide la pile
  // d'éléments ouverts.
  // ⚠️ À APPELER SUR TOUS LES CHEMINS DE SORTIE DU SCRIPT, y compris celui où le
  // script a été interrompu : sinon le point d'insertion FUIT et le
  // document.write du script SUIVANT atterrit au mauvais endroit. Le J2 le
  // rend observable SANS interprète : après une analyse complète d'une page à
  // deux <script>, has_insertion_point() doit être FAUX.
  // Cas : web_html_parser_leaves_no_insertion_point_behind
  void resume_after_script();

  // LA PORTE DE document.write(), branchée sur DomHost::set_write_hook().
  [[nodiscard]] dom::WriteOutcome document_write(std::string_view utf8);

  [[nodiscard]] bool suspended() const;
  [[nodiscard]] bool has_insertion_point() const;
  [[nodiscard]] size_t reentry_refusals_for_tests() const;
  [[nodiscard]] const TreeBuilder& tree_builder() const;   // discovered_encoding()

 private:
  InputStream in_;
  Tokenizer tok_;
  TreeBuilder tb_;
  bool suspended_ = false;
  bool in_pump_ = false;   // ⚠️ document_write() le REFUSE quand il est vrai
  size_t reentry_refusals_ = 0;
};
```

> **Ce qui est reporté, et déclaré :** le WHATWG impose en réalité à `document.write()` de
> *« have the HTML parser process the input stream before returning »*. Ce modèle-ci ne le fait
> pas : la reprise a lieu quand le script rend la main. Conséquence observable **unique** :
> `document.write("<script>x</script>")` fera tourner le script intérieur *après* la fin du
> script extérieur, pas pendant. L'**ordre des octets** reste correct dans tous les cas (le
> point d'insertion avance). Le mécanisme normatif — niveau d'imbrication de script, drapeau de
> pause, abandon des invocations imbriquées — atterrit au **J3**, dans `parser.cpp` **seul** ;
> `tokenizer.cpp` ne bouge pas. Écrit ici pour que personne ne croie l'avoir implémenté.

### 7.6 La boucle de production, et `kFeedSlice`

```cpp
// src/web/engine/html_page.cpp -- le corps de HtmlPage::layout()
//
// ⚠️ L'ANALYSE VIT DANS layout(), PAS DANS LE CONSTRUCTEUR ET PAS DANS UNE
// SECONDE VIRTUELLE `advance()`. Le constructeur n'a pas d'Interrupt
// (apply_response(), renderer.cpp:219, n'en reçoit pas) : y analyser 8 Mio de
// RAWTEXT rendrait le J2 ININTERRUPTIBLE et ferait sauter le budget de 100 ms du
// §14.3 du maître. Et un second virtuel `advance()` plus un second drapeau
// `needs_parse` doublerait la machine à états de run() sans rien rendre
// observable au J2.
Halt HtmlPage::layout(uint16_t cols, Interrupt& in) {
  while (!parse_done_) {
    switch (parser_.pump(in)) {
      case ParseStatus::Done:        parse_done_ = true; break;
      case ParseStatus::Interrupted: return Halt::Stopped;
      case ParseStatus::AwaitingScript:
        // LA SPÉCIFICATION OBSERVABLE DU J2, ET CE N'EST PAS UN BOUCHON :
        // « les scripts ne font rien ». Le chemin est traversé POUR DE VRAI dès
        // qu'une page contient un <script> ; seul le CORPS attend le J3, où ce
        // bloc devient bind::run_script(host_, parser_.pending_script()).
        //
        // ⚠️ AUCUN JOURNAL ICI, ET AUCUN COMPTEUR NON PLUS. La conception
        // écrivait journal_.note(...) : web/engine gagnerait une arête vers
        // daemon/ que couches.py n'exempte que pour web/renderer, et HtmlPage
        // cesserait d'être testable sans fichier. Un `scripts_ignored_` aurait
        // été pire : un champ SANS LECTEUR dans le fichier même qui existe pour
        // fermer ce défaut. La déclaration à l'utilisateur passe par la PAGE --
        // le mode lecture rend chaque <script> du corps comme une rangée
        // « ⟨script ignoré⟩ » (§10.3), depuis l'ÉLÉMENT, qui est dans l'arbre.
        parser_.resume_after_script();
        break;
      case ParseStatus::NeedInput:
        // LA TRANCHE SUIVANTE. C'est ce bloc qui rend la reprise au milieu d'un
        // jeton exercée en PRODUCTION, sur chaque page. Au J5a les tranches
        // viennent de la socket : ce bloc ne change pas.
        if (fed_ >= src_.size()) { parser_.append(dec_.finish()); parser_.close(); break; }
        parser_.append(dec_.decode(next_slice()));
        break;
    }
    maybe_restart_encoding();               // §6, une seule fois par document
  }
  return builder_.rebuild(doc_, cols, in, list_);   // §10.2
}
```

> **`kFeedSlice` — chercher le PLUS PETIT acceptable, pas le plus grand.** L'argument de
> `kScanChunk = 4096` (`page.cpp:79`) **ne se transporte pas** : `kScanChunk` borne un balayage
> d'indices, `kFeedSlice` borne une **frontière de reprise**, et sa valeur décide de ce que la
> production exerce. À 4096, une fixture de 300 octets ne traverse **aucune** reprise au milieu
> d'un nom d'attribut ; à 256 ou 512, chaque page ordinaire en traverse plusieurs.
> **Valeur provisoire : 512, déclarée non mesurée.** Protocole de mesure, celui de
> `kMaxFileBytes` : dix passes, quatre formes de document, **minimum et maximum rapportés
> séparément**, et le pire intervalle entre deux consultations d'`Interrupt`. Un budget se juge
> sur le **maximum**. Question ouverte n° 1 du §18.

---

## 8. Le DOM — `web/dom`

### 8.1 La poignée

```cpp
// src/web/dom/node.hpp
namespace sshos::web::dom {

// UNE POIGNÉE, JAMAIS UN POINTEUR.
// ⚠️ LA GÉNÉRATION N'EST PAS UNE PRÉCAUTION D'ARÈNE, C'EST LA CONDITION DE
// document.write. Pendant qu'un analyseur est suspendu, un script peut retirer
// un nœud que la pile d'éléments ouverts tient encore, et garder une référence
// sur un nœud détaché. Sans `gen`, une case recyclée rend une poignée VALIDE ET
// FAUSSE : l'analyseur reprend en insérant sous le mauvais parent, ou un script
// lit les attributs d'un AUTRE élément. Ni le compilateur, ni ASan, ni un test
// ne le voient. Et l'ajouter au J3 change la TAILLE de NodeId et chaque
// comparaison dans web/dom, web/html, web/paint, web/bind : c'est une réécriture
// transverse, donc c'est livré maintenant.
// ⚠️ `gen` NE VAUT JAMAIS 0 SUR UN NŒUD VIVANT, et le rebouclage SAUTE zéro.
struct NodeId {
  uint32_t index = 0;
  uint32_t gen = 0;
  [[nodiscard]] constexpr bool valid() const { return gen != 0; }
  bool operator==(const NodeId&) const = default;
};
inline constexpr NodeId kNullNode{};

enum class NodeKind : uint8_t { Document, DocumentType, Element, Text, Comment };
struct Attr { std::string name, value; };

// UNE ÉTENDUE DANS LA SOURCE, EN OCTETS DU FLUX DÉCODÉ.
// ⚠️ DEUX size_t NUS ET NON DEUX SourcePos : SourcePos vit dans
// web/engine/page.hpp, qui inclut web/wire/wire.hpp (page.hpp). Le nommer ici
// traînerait le protocole du fil dans l'arbre, et web/engine reviendrait en sens
// inverse -- un cycle d'en-têtes que couches.py ne cherche pas (règle R-C2).
// C'est web/engine qui convertit.
struct SourceSpan { size_t begin = 0; size_t end = 0; };
}  // namespace sshos::web::dom
```

### 8.2 Le document : aucune méthode publique n'écrit

```cpp
// src/web/dom/document.hpp
// ⚠️ AUCUNE MÉTHODE PUBLIQUE NON-const, SANS AUCUNE EXCEPTION. Ce n'est pas un
// style, c'est LA mécanique de « il n'existe pas d'autre porte à oublier de
// brancher » (§5 du maître) : Mutation est le SEUL friend, donc le seul chemin
// d'écriture, donc le seul endroit où une invalidation peut être oubliée. Un
// constructeur d'arbre qui voudrait contourner la porte NE COMPILE PAS.
// ⚠️ CETTE PROMESSE S'EST DÉJÀ CASSÉE UNE FOIS SUR LE PAPIER : une conception
// déclarait la phrase ci-dessus puis exposait, trois lignes plus bas, un
// `void clear_dirty_subtree(NodeId, uint16_t)` public et non-const. La marque
// monotone du §9 de la spec du J2 rend la rechute IMPOSSIBLE -- il n'y a rien à nettoyer, donc
// rien à exposer.
class Document {
 public:
  Document();
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;

  [[nodiscard]] NodeId root() const;
  [[nodiscard]] bool alive(NodeId n) const;   // index dans les bornes ET gen concordante

  // TOUS LES LECTEURS RENDENT UN optional ET SONT [[nodiscard]]. Une poignée
  // périmée doit produire une ABSENCE que l'appelant est OBLIGÉ de regarder,
  // jamais une valeur par défaut plausible : un kind() qui rendrait `Document`
  // sur une poignée morte est un mensonge silencieux.
  [[nodiscard]] std::optional<NodeKind> kind(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> parent(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> first_child(NodeId n) const;
  [[nodiscard]] std::optional<NodeId> next_sibling(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> local_name(NodeId n) const;
  [[nodiscard]] std::optional<std::string_view> data(NodeId n) const;   // Text / Comment
  [[nodiscard]] std::optional<std::string_view> attr(NodeId n, std::string_view name) const;
  [[nodiscard]] std::optional<SourceSpan> span(NodeId n) const;

  // LES CINQ ACCÈS NOMMÉS -- exactement ceux que web/bind exposera au J3
  // (document.head, document.body, getElementById, document.title,
  // document.baseURI). ET LES CINQ ONT UN APPELANT DE PRODUCTION AU J2 :
  //   head()          <- title(), qui balaie les enfants de <head>
  //   body()          <- ReadingModeBuilder::rebuild(), son point de départ
  //   element_by_id() <- le défilement de fragment (§12)
  //   title()         <- Status::title (renderer.cpp:492)
  //   base_url()      <- la résolution d'un a[href] cliqué (§12)
  [[nodiscard]] NodeId head() const;
  [[nodiscard]] NodeId body() const;
  [[nodiscard]] NodeId element_by_id(std::string_view id) const;
  [[nodiscard]] std::string_view title() const;
  [[nodiscard]] const Url& base_url() const;

  // LE DOCTYPE, POSÉ ET LISIBLE. Ses trois champs exotiques n'ont pas de lecteur
  // avant le mode quirks (J4) -- mais un champ ÉCRIT ET NON LISIBLE serait pire
  // qu'une méthode sans appelant : de la mémoire en écriture seule.
  [[nodiscard]] std::optional<NodeId> doctype() const;
  [[nodiscard]] std::optional<std::string_view> doctype_public_id() const;
  [[nodiscard]] std::optional<std::string_view> doctype_system_id() const;
  [[nodiscard]] bool force_quirks() const;

  [[nodiscard]] size_t node_count_for_tests() const;   // vivants ; borne du fuzz

  // LA MARQUE DE SALETÉ -- §9 de la spec du J2. Purement en LECTURE : rien ne se nettoie, donc il
  // n'y a pas de second écrivain à exposer.
  // ⚠️ PAS DE last_modified(n) PAR NŒUD (décision 7 de l'utilisateur) : ni
  // l'accesseur, ni le champ. 8 octets par nœud, soit 8 Mio au plafond, pour un
  // consommateur -- l'invalidation par nœud -- qui n'arrive qu'au J4. Sur une
  // FEUILLE, subtree_modified() EST déjà la date de sa propre modification.
  [[nodiscard]] uint64_t revision() const;
  [[nodiscard]] uint64_t subtree_modified(NodeId n) const;
  [[nodiscard]] size_t propagation_steps_for_tests() const;

  // LE PLAFOND DE NŒUDS, symétrique de Loader::kMaxFileBytes et pour la même
  // raison : le moteur tourne sous RLIMIT_AS, et kMaxFileBytes (8 Mio, loader.hpp:152)
  // laisse passer ~2,8 M d'éléments à trois octets (`<b>`). PUBLIQUE pour qu'un
  // cas construise une charge EXACTEMENT à la limite, comme kMaxDataUrlBytes.
  static constexpr size_t kMaxNodes = 1u << 20;

 private:
  friend class Mutation;                        // LA PORTE UNIQUE
  struct Slot {
    NodeKind kind = NodeKind::Element;
    uint32_t gen = 0;
    NodeId parent, first, last, prev, next;     // `last`/`prev` sont INTERNES :
    std::string name;                           //   dénouer en O(1) les exige,
    std::string data;                           //   rien ne les LIT au J2, donc
    std::vector<Attr> attrs;                    //   aucun accesseur public.
    SourceSpan span;
    uint64_t subtree = 0;                       // §9
    bool alive = false;
  };
  // ⚠️ RÉFÉRENCE-STABLE, ET C'EST UNE DÉCISION, PAS UN GOÛT. Un std::deque ne
  // DÉPLACE JAMAIS un créneau existant à l'ajout, donc un string_view rendu par
  // data()/local_name()/attr() survit à la CROISSANCE de l'arène. Avec un
  // std::vector<Slot>, une chaîne SSO se déplace avec le créneau et la vue PEND
  // -- rien en Release, un crash sous ASan au dix-millième nœud, c'est-à-dire
  // seulement sur de vraies pages, au J5a, quand plus personne ne regarde ce
  // fichier. C'est le risque le PLUS PROBABLE de ce jalon, parce que
  // std::vector est le réflexe et que le deque a l'air d'une coquetterie.
  // Cas : web_dom_a_text_view_survives_ten_thousand_insertions (sous ASan)
  std::deque<Slot> slots_;
  std::vector<uint32_t> free_;
  std::unordered_map<std::string, NodeId> ids_;
  uint64_t revision_ = 0;
  size_t propagation_steps_ = 0;
};
```

> **`attrs` est un `vector`, pas une `map`.** L'ordre de document des attributs est
> **observable** depuis JS (`element.attributes`), et une `map` le perd sans retour. Passer de
> `map` à `vector` au J3 réécrirait l'analyse d'attributs, la règle du doublon WHATWG (« le
> PREMIER gagne ») et chaque golden. Cas d'école du critère d'admission (a).
>
> **Contrat de durée de vie, dit une fois :** tout `string_view` rendu par `Document` est
> valide **jusqu'à la prochaine mutation de ce nœud-là**. `web/bind` copiera immédiatement
> vers une chaîne JS.

### 8.3 La porte

```cpp
// src/web/dom/mutation.hpp
// LA PORTE UNIQUE DU DOM. Le constructeur d'arbre de web/html (J2) et web/bind
// (J3) n'ont AUCUN autre verbe. Chaque méthode se termine par touch() : c'est
// parce qu'il n'y a qu'une porte qu'on ne peut pas en oublier une.
// NI COPIABLE NI DÉPLAÇABLE : une seconde Mutation ne serait pas FAUSSE (l'état
// vit dans le Document), mais elle rendrait impossible de dire, en lisant un
// constructeur, QUI a le droit d'écrire.
class Mutation {
 public:
  explicit Mutation(Document& doc);
  Mutation(const Mutation&) = delete;
  Mutation& operator=(const Mutation&) = delete;

  // ---- CRÉATION. Nœud DÉTACHÉ. Rendent kNullNode si kMaxNodes est atteint :
  // JAMAIS une exception, JAMAIS un abort. Le moteur digère des octets venus
  // d'Internet ; une limite de ressource est un REFUS, pas une mort.
  [[nodiscard]] NodeId create_element(std::string_view local_name, SourceSpan span);
  [[nodiscard]] NodeId create_text(std::string_view data, SourceSpan span);
  [[nodiscard]] NodeId create_comment(std::string_view data, SourceSpan span);
  [[nodiscard]] NodeId create_doctype(std::string_view name, std::string_view public_id,
                                      std::string_view system_id, SourceSpan span);

  // ---- STRUCTURE : UNE SEULE PRIMITIVE D'INSERTION, et c'est délibéré.
  // appendChild, insertBefore et replaceChild du DOM sont TOUTES celle-ci ;
  // `before == kNullNode` = en dernier. Deux méthodes auraient pu diverger sur
  // la vérification de cycle, le détachement préalable ou la marque de saleté ;
  // une seule ne le peut pas. Le J2 n'utilise que la première forme :
  // `before != kNullNode` est une VALEUR DE PARAMÈTRE éteinte, pas une seconde
  // méthode à entretenir.
  //
  // Rend FAUX, sans rien faire, sur : poignée morte (kNullNode compris), `child`
  // ancêtre de `parent` ou `parent` lui-même, `before` qui n'est pas enfant de
  // `parent`, `parent` ni Document ni Element. Détache d'abord `child` de son
  // parent actuel s'il en a un, et marque LES DEUX parents.
  //
  // ⚠️ LE REFUS DE kNullNode N'EST PAS DE LA DÉFENSE, C'EST LE CONTRAT. Le
  // constructeur d'arbre ne teste PAS les retours de create_*() : il enchaîne.
  // Au plafond de nœuds, create_element() rend kNullNode, insert_before() le
  // refuse, et tout le sous-arbre qui en dépend devient une suite de
  // non-opérations -- l'analyse se termine PROPREMENT sur un document TRONQUÉ au
  // lieu de planter. C'est aussi ce qui donne à Document::alive() son producteur
  // de « faux » RÉEL au J2.
  [[nodiscard]] bool insert_before(NodeId parent, NodeId child, NodeId before);

  // DÉTACHE. Le nœud et son sous-arbre restent VIVANTS (poignées valides) tant
  // qu'ils sont référencés -- c'est la sémantique du DOM, et c'est ce qui
  // permettra au J3 qu'un script garde une référence sur un nœud détaché.
  //
  // ⚠️ CONTRAT D'ORDRE, ET IL A UN PIÈGE CHER : la marque de saleté va sur
  // l'ANCIEN PARENT, jamais sur l'enfant retiré. L'enfant n'a plus de chaîne
  // d'ancêtres à remonter, et le marquer laisserait la boîte de l'ancien parent
  // PROPRE -- c'est-à-dire LE PARAGRAPHE SUPPRIMÉ QUI RESTE À L'ÉCRAN.
  // Cas : web_dom_removing_a_child_marks_the_old_parent_not_the_child
  [[nodiscard]] bool remove(NodeId child);

  // ---- ATTRIBUTS. Écrase si le nom existe, ajoute sinon, ORDRE D'INSERTION
  // CONSERVÉ. SEUL ÉCRIVAIN de la table d'identifiants (element_by_id) : premier
  // arrivé gagne, ce qui, en analyse par ajout seul, EST l'ordre d'arbre.
  [[nodiscard]] bool set_attr(NodeId elem, std::string_view name, std::string_view value);

  // ---- TEXTE. LE CAS CHAUD DU TOKENISEUR : les caractères arrivent UN PAR
  // JETON et le constructeur d'arbre les colle au dernier nœud Text plutôt que
  // d'en créer un par point de code. `span.end` est ÉTENDU -- c'est ce qui garde
  // text_in_range() exact sur un texte produit par mille jetons.
  [[nodiscard]] bool append_data(NodeId text_node, std::string_view data, SourceSpan span);
  [[nodiscard]] bool set_data(NodeId node, std::string_view data, SourceSpan span);

  // ---- DESTRUCTION EN MASSE, ÉCRITE EN TERMES DE remove(). C'est ce qui donne
  // à remove() un appelant de PRODUCTION dès le J2 (le redémarrage d'encodage,
  // §6) au lieu de la laisser éteinte jusqu'au J3.
  void clear_children(NodeId parent);

  // ---- DESTRUCTION DÉFINITIVE : libère le créneau et INCRÉMENTE `gen` (en
  // sautant zéro). C'est elle, et elle seule, qui donne son sens à NodeId::gen.
  [[nodiscard]] bool destroy(NodeId node);

 private:
  void touch(NodeId n);        // LE SEUL ÉCRIVAIN DE LA MARQUE. §9 de la spec du J2.
  Document& doc_;
};
```

### 8.4 Ce qui donne à la porte ses appelants de production au J2

1. **`TreeBuilder`** — des milliers d'appels par page sur `create_element`, `create_text`,
   `create_comment`, `create_doctype`, `insert_before(p, c, kNullNode)`, `set_attr`,
   `append_data`. **Sept verbes sur onze, vivants.**
2. **Le redémarrage d'encodage** (§6) — `remove()`, `clear_children()`, `alive()`,
   `revalidate_open_elements()`. **Neuf sur onze.**
3. **`DomHost`** construit une `Mutation` **par appel** — donc JavaScript, au J3, écrira
   littéralement par la même porte que le constructeur d'arbre.

⚠️ **Vérifiable par grep, et c'est une case de revue du plan, pas une sortie d'outil :**
**exactement deux fichiers de `src/` construisent une `dom::Mutation`** —
`web/html/tree_builder.cpp` et `web/dom/host.cpp`. Un troisième est un défaut de conception,
pas une opinion.

**Ce qui n'est PAS écrit au J2** — et ce n'est pas « livré orphelin », c'est **pas écrit** :
`remove_attribute()` (deux lignes, aucun contrat propre, à écrire au J3 avec son appelant),
`previous_sibling()` / `last_child()` / `child_count()` / `attrs()` (aucun lecteur : le
constructeur d'arbre tient sa propre pile, le mode lecture descend
`first_child`/`next_sibling`, l'activation de lien remonte `parent`). **Les quatre champs
qu'il faut STOCKER — `last`, `prev`, le nom brut, l'ordre des attributs — le sont** ; ce sont
les accesseurs qui attendent, et un accesseur est un ajout d'une ligne.

---

## 9. La marque de saleté : monotone, jamais nettoyable

C'est la couture où les trois conceptions ont échoué, chacune à sa façon.

```cpp
// dans Mutation -- LE SEUL ÉCRIVAIN, et il n'y a qu'un point
void Mutation::touch(NodeId n) {
  if (!doc_.alive(n)) return;
  const uint64_t rev = ++doc_.revision_;
  for (NodeId a = n; a.valid(); a = doc_.at(a).parent) {
    Document::Slot& s = doc_.at(a);
    if (s.subtree >= rev) break;      // L'ARRÊT ANTICIPÉ
    s.subtree = rev;
    ++doc_.propagation_steps_;
  }
}
```

Rien n'est jamais **effacé**. Chaque consommateur garde **sa propre** ligne de flottaison
(`built_at_revision`), et « ce sous-arbre est périmé pour moi » s'écrit
`doc.subtree_modified(n) > mon_watermark`. Cinq conséquences, toutes structurelles :

1. **Il n'existe aucune méthode de nettoyage**, donc aucune seconde porte d'écriture sur
   `Document`, donc la promesse du §8.2 ne peut pas se casser.
2. **Le nettoyage partiel qui rend l'arrêt anticipé menteur est impossible** — la pire classe
   de bogue (intermittent, dépendant de l'ordre des mutations, invisible en test unitaire). Il
   n'est plus atténué par une discipline : il **n'existe plus**.
3. **Le style (J4) et la liste d'affichage se salissent et se nettoient indépendamment** sur le
   même arbre, chacun avec sa ligne de flottaison, **sans un octet de plus dans le DOM**.
4. **La largeur redevient une entrée de péremption de premier rang** (§10.2).
5. **Les bits de RAISON (`Style`, `Layout`, `Attributes`) ne sont PAS livrés.** Sans CSS et
   sans JS, aucun lecteur ne les distingue. Les ajouter au J4 est un `uint8_t` dans un `struct`
   **privé** d'un seul fichier, plus trois lignes dans `touch()` : un **ajout**.

**Le coût, dit honnêtement.** `revision_` s'incrémente **par mutation**, donc l'arrêt anticipé
ne se déclenche qu'à l'intérieur d'une mutation qui touche deux parents (un déplacement). Coût
réel : **O(profondeur) par mutation**, soit O(n × profondeur) pour une analyse complète — de
l'ordre de 7,5 M d'écritures d'entier au plafond `kMaxNodes` à profondeur 15. C'est quelques
millisecondes, et c'est **mesuré**, pas supposé : `propagation_steps_for_tests()` est lu par un
cas. Écrit ainsi plutôt que de revendiquer un gain d'arrêt anticipé que ce schéma n'obtient
pas : « une rafale coûte O(profondeur) au TOTAL » n'est vrai qu'avec des bits booléens.

**Les lecteurs de la marque au J2, et celui qui ne compte pas :**

| Lecteur | Chemin de production | Ce qui casse si on le retire |
|---|---|---|
| `subtree_modified(owner) > built_at_revision` | seconde mise en page après un `Stop` (`needs_layout` reste vrai) | les blocs déjà bâtis sont refaits → `blocks_rebuilt_for_tests()` bouge |
| `built_at_cols != cols` | `Viewport` à largeur changée (`renderer.cpp:322`) | **écran blanc** |
| `revision()` | l'estampille posée par `rebuild()` sur chaque bloc reconstruit | la ligne de flottaison n'avance jamais → tout est refait à chaque tour |
| ~~`revision()` pour garder `Status::title`~~ | — | **rien** : `same_status()` (`renderer.cpp:207-209`) compare déjà `title` et n'émet que sur changement. **Ce n'est donc PAS compté comme un lecteur**, et c'est dit ici pour que personne ne l'invoque |

⚠️ **Ce qu'il a fallu vérifier avant d'écrire tout ce §** : une conception justifiait ses bits
sales par « un `Viewport` qui ne change que la hauteur arrive avec un document inchangé, donc le
mémo d'époque a un producteur ». **Faux.** `renderer.cpp:322` ne pose `needs_layout` que si la
**largeur** a changé, et `run()` ne descend dans la passe de mise en page que sous
`if (st.needs_layout && st.page && st.cols != 0)` (`:428`). **Une hauteur seule n'atteint jamais
`layout()`** : ce mémo-là n'avait aucun lecteur.

---

## 10. Le mode lecture — `web/paint`

### 10.1 La liste d'affichage

```cpp
// src/web/paint/display_list.hpp
namespace sshos::web::paint {

// UN SEGMENT DE TEXTE STYLÉ PORTANT SON DÉCALAGE SOURCE (décision 2).
// `col_source` a EXACTEMENT l'invariant de PlainTextPage::Row::col_offset
// (page.hpp:143-150) : une entrée par colonne réellement peinte, ni plus (une
// cellule sélectionnable et invisible) ni moins.
struct Segment {
  std::string text;                  // UTF-8 assaini : aucun octet de contrôle
  sshos::Style style;                // render/cell.hpp:63, TEL QUEL, pas un second type
  std::vector<size_t> col_source;    // colonne -> décalage OCTET du flux décodé
  dom::NodeId node;                  // hit-test et clic sur a[href]
};
struct RowLine { std::vector<Segment> segments; };

// UN BLOC : l'unité de reconstruction, et c'est le MÊME découpage qu'une boîte
// de bloc au J4. Ce n'est donc PAS une structure du J2 à jeter.
struct Block {
  dom::NodeId owner;
  std::vector<RowLine> rows;
  uint64_t built_at_revision = 0;
  uint16_t built_at_cols = 0;        // ⚠️ LA MOITIÉ QUI MANQUAIT -- voir §10.2
};

class DisplayList {
 public:
  [[nodiscard]] uint32_t height() const;
  [[nodiscard]] const RowLine& row(uint32_t y) const;

  // LISENT LA LISTE, JAMAIS LA GRILLE (§9 et §12 du maître). Ce sont eux que
  // HtmlPage::text_in_range() et HtmlPage::source_at() appellent.
  // ⚠️ CE N'EST PAS source.substr(a, b-a) : sur `<b>gras</b>` ils rendent
  // « gras », jamais la balise, et les références de caractères y sont déjà
  // résolues. Cas : web_paint_text_in_range_skips_the_tags
  [[nodiscard]] std::string text_in_range(size_t a, size_t b) const;
  [[nodiscard]] std::optional<size_t> source_at(uint16_t x, uint32_t abs_row) const;

  // LE CLIC SUR a[href] (décision 4). Rend le NŒUD, pas l'URL : la résolution
  // relative appartient à web/engine, qui a la base.
  [[nodiscard]] dom::NodeId node_at(uint16_t x, uint32_t abs_row) const;

  // FRÈRE EXACT de PlainTextPage::layout_count_for_tests() (page.hpp:135) : il
  // rend observable la MÊME propriété, transposée -- un défilement ne rebâtit
  // rien, et une seconde mise en page sans mutation ni changement de largeur ne
  // rebâtit AUCUN bloc.
  [[nodiscard]] uint32_t blocks_rebuilt_for_tests() const;
};
```

### 10.2 Le constructeur, et le piège du redimensionnement

```cpp
// src/web/paint/reading_mode.hpp
class ReadingModeBuilder {
 public:
  // RECONSTRUIT SEULEMENT LES BLOCS PÉRIMÉS.
  //
  // ⚠️ IL N'Y A PAS DE list.clear(). Un bloc est PÉRIMÉ ssi
  //     doc.subtree_modified(b.owner) > b.built_at_revision
  //  || b.built_at_cols != cols
  //  || le bloc n'existe pas encore.
  // Un changement de LARGEUR n'est PAS une mutation du DOM : le piloter par un
  // vidage de la liste ferait qu'aucune marque ne serait périmée et que
  // rebuild() ne produirait RIEN -- ÉCRAN BLANC AU PREMIER REDIMENSIONNEMENT, en
  // production, au J2. Une des trois conceptions portait exactement ce défaut,
  // et aucun de ses sept cas ne pouvait le voir (tous à `cols` constant). Le J1
  // avait pourtant web_page_source_at_survives_a_resize : la couverture aurait
  // RÉGRESSÉ. Cas : web_paint_reading_mode_a_width_change_rebuilds_every_block
  //
  // ⚠️ INTERRUPTIBLE ET REPRENABLE, ET C'EST OBLIGATOIRE, PAS UN LUXE : sur
  // in.stopped() on rend Halt::Stopped en laissant les blocs DÉJÀ reconstruits
  // AVEC leur built_at_revision et leur built_at_cols à jour. La reprise
  // (renderer.cpp, `needs_layout = (h != Done)`) repart des blocs encore
  // périmés. SANS CETTE REPRISE, un Stop répété ferait RECOMMENCER à chaque tour
  // et le document n'avancerait jamais.
  // Cas : web_paint_reading_mode_an_interrupted_rebuild_resumes_where_it_stopped
  //
  // GRAIN DE L'INTERRUPTION : la RANGÉE, plus un poll tous les kScanChunk
  // glyphes à l'intérieur d'une rangée -- exactement les deux grains de
  // wrap_line() (page.cpp), et pour la même raison : ni le bloc seul (un <pre>
  // de 8 Mio est UN bloc) ni le glyphe seul (une page de mille <p> courts) ne
  // borne l'autre forme.
  [[nodiscard]] Halt rebuild(const dom::Document& doc, uint16_t cols,
                             Interrupt& in, DisplayList& out);
};
```

### 10.3 Ce que chaque élément rend

La table du J2 associe un style à un **élément**, jamais à un style calculé — il n'y a pas de
CSS. Au J4, `web/css` la remplace et cette table devient le **repli**.

| Élément | Rendu |
|---|---|
| `h1` … `h6` | `attr::Bold`, une rangée vide avant ; `h1` et `h2` reçoivent en plus un filet `─` pleine largeur sous le titre (`-` si `!profile.utf8`) |
| `p`, `div`, élément inconnu | bloc, replié à `cols` sur les frontières de mots, une rangée vide entre deux blocs |
| `ul` / `ol` / `li` | marqueur `• ` ou `N. `, retrait de 2, **retrait suspendu** sur les rangées de continuation ; les imbrications ajoutent 2 par niveau |
| `blockquote` | retrait de 2, préfixe `│ ` (`| ` en ASCII) sur **chaque** rangée |
| `pre` | espaces et retours à la ligne **préservés verbatim**, replié brutalement à la colonne, **jamais tronqué** — le mode lecture ne perd jamais de contenu (question ouverte n° 4, §18) |
| `hr` | une rangée de `─` pleine largeur (`-` en ASCII) |
| `br` | force une nouvelle rangée dans le bloc courant |
| `em`, `i` | `attr::Italic` |
| `strong`, `b` | `attr::Bold` |
| `code`, `kbd`, `samp` (en ligne) | `attr::Reverse` — **le seul attribut d'`attr::` qui reste lisible sur TOUTES les profondeurs, `Mono16` compris, sans dépendre d'une couleur**. `Dim` dirait « moins important », l'exact contraire de ce que du code veut dire |
| `a[href]` | `attr::Underline` **en permanence** (§12 du maître, règle 4 — `:hover` est impossible et ne le sera jamais), et le `NodeId` de l'ancre dans `Segment::node` |
| `script` dans le corps | une rangée `attr::Dim` : `⟨script ignoré : aucun moteur JavaScript avant le jalon 3⟩` |
| `style`, `title`, `head` et ses enfants | **rien** — le contenu est tokenisé en RAWTEXT/RCDATA puis n'est pas peint |
| commentaires, `<!DOCTYPE>` | **rien** |

**Les espaces sont réduits** (suites d'espaces, tabulations et retours à la ligne → un espace
unique) partout **sauf** dans `pre`. C'est la règle CSS `white-space: normal`, appliquée ici
par élément faute de cascade.

⚠️ **La rangée « script ignoré » est une DÉCLARATION à l'utilisateur, pas l'oracle de la
suspension.** Un tokeniseur qui traiterait `<script>` comme `<style>` — contenu jeté, aucune
suspension — produirait exactement la même rangée. L'oracle de la suspension est ailleurs :
`-Wswitch` sur `ParseStatus`, l'oracle O2, `reentry_refusals_for_tests()`, et
`web_html_parser_leaves_no_insertion_point_behind`. Dit ici parce que confondre les deux ferait
croire le chemin couvert.

---

## 11. Le protocole d'objet hôte — `web/dom/host`

**`web/js` n'existe pas au J2, et aucun de ses types n'est écrit.** Écrire `js::Value`,
`js::Interp`, `js::Marker` aujourd'hui, ce serait deviner trois fois — valeur boxée ou
NaN-boxing, chaînes internées ou non, marquage ou comptage — sans aucun appelant pour corriger
la devinette. `web/bind`, au J3, mappera `dom::HostValue` ⟷ `js::Value` : c'est un **ajout**
dans un module qui n'existe pas encore.

```cpp
// src/web/dom/host.hpp
// LA VALEUR QUI TRAVERSE LA FRONTIÈRE. DÉLIBÉRÉMENT PAUVRE : six formes, aucune
// fonction, aucun objet, aucune référence à un tas JS.
//
// ⚠️ `NodeId` DANS LA VALEUR EST LE POINT ENTIER DE L'ARÈNE À POIGNÉES : un nœud
// traverse le pont comme une poignée À GÉNÉRATION, jamais comme un pointeur. Une
// référence JS gardée à travers un removeChild() puis un recyclage est alors
// REJETÉE (StaleHandle) au lieu de lire un AUTRE élément. La génération du DOM
// fait ainsi le travail d'un ramasse-miettes pour l'arête JS -> DOM : pas de
// cycle entre deux tas, pas d'enveloppe à enraciner. C'est la seconde fois que
// `gen` paie, et c'est ce qui rend le pari bon marché.
//
// ⚠️ `Object` ET `Function` SONT ABSENTS, ET C'EST VOLONTAIRE. Les ajouter au
// J3/J7 CASSERA la compilation de chaque std::visit exhaustif écrit ici -- le
// seul garde du compilateur qui ferme le défaut « née sans appelant » sur autre
// chose qu'une virtuelle.
struct HostUndefined { bool operator==(const HostUndefined&) const = default; };
struct HostNull      { bool operator==(const HostNull&) const = default; };
using HostValue = std::variant<HostUndefined, HostNull, bool, double, std::string, NodeId>;

// SIX VALEURS, ET UNE A ÉTÉ RETIRÉE : `NotCallable` a été écrite puis coupée --
// call_method() sur un nom inconnu rend NoSuchProperty, qui dit la même chose, et
// une septième valeur aurait obligé chaque switch futur à une branche que rien ne
// produit jamais.
//
// ⚠️ `NoSuchProperty` N'EST PAS `Ok` AVEC `undefined`, et c'est la seule décision
// de ce fichier qui ne se rattrape pas après coup : sans elle, l'interprète ne
// peut pas remonter une chaîne de prototypes, `in` ne marche pas, et
// `if (document.foo)` ne se comporte pas comme partout ailleurs. La rétablir au
// J3 touche CHAQUE liaison écrite d'ici là.
enum class HostStatus : uint8_t {
  Ok, NoSuchProperty, NotWritable, StaleHandle, WrongType, Throws,
};

// LE PROTOCOLE. TROIS VERBES -- lire, écrire, appeler -- plus les DEUX
// énumérateurs qui les rendent VÉRIFIABLES SANS JAVASCRIPT.
class HostObject {
 public:
  virtual ~HostObject() = default;
  [[nodiscard]] virtual HostStatus get_property(NodeId self, std::string_view name,
                                                HostValue& out) const = 0;
  [[nodiscard]] virtual HostStatus set_property(NodeId self, std::string_view name,
                                                const HostValue& v) = 0;
  [[nodiscard]] virtual HostStatus call_method(NodeId self, std::string_view name,
                                               const std::vector<HostValue>& args,
                                               HostValue& out) = 0;

  // ⚠️ CES DEUX-CI SONT LA RAISON POUR LAQUELLE CETTE COUTURE EST DISCRIMINANTE
  // SANS JAVASCRIPT, et elles ne sont pas là « pour for...in ». Un cas parcourt
  // property_names(self) et exige get_property() == Ok sur CHACUN ; le fuzzeur
  // tire ensuite des noms au hasard et exige NoSuchProperty sur tout ce qui n'y
  // figure PAS. L'équivalence dans les DEUX SENS ferme mécaniquement le défaut
  // signature, transposé : une propriété ANNONCÉE et non branchée ne passe pas,
  // et une propriété BRANCHÉE et non annoncée non plus. C'est la seule fermeture
  // mécanique dont dispose la seule couture que -Wswitch ne peut pas atteindre
  // (ce sont des VIRTUELLES, §15.1 du maître).
  [[nodiscard]] virtual std::vector<std::string> property_names(NodeId self) const = 0;
  [[nodiscard]] virtual std::vector<std::string> method_names(NodeId self) const = 0;
};

class DomHost final : public HostObject {
 public:
  explicit DomHost(Document& doc);
  // … les cinq override …

  // LE PONT VERS LE POINT D'INSERTION DU TOKENISEUR, écrit en std::function
  // EXACTEMENT parce que web/dom n'a pas le droit de connaître web/html (§4.2,
  // et couches.py le vérifie). C'est HtmlPage qui l'installe, et c'est ce qui
  // rendra document.write("<b>x</b>") possible au J3 SANS jamais créer l'arête
  // interdite. SANS LUI, le J3 découvrirait que document.write exige cette
  // arête, et le correctif d'urgence serait un #include que couches.py rejette
  // -- c'est-à-dire une réécriture du pont sous pression.
  //
  // ⚠️ LE TYPE DE RETOUR VIT DANS web/dom (write_outcome.hpp, §4.2), PAS DANS
  // web/html : le nommer depuis ici créerait l'arête que ce std::function existe
  // pour éviter.
  using WriteHook = std::function<WriteOutcome(std::string_view)>;
  void set_write_hook(WriteHook h);

 private:
  Document* doc_;
  WriteHook write_;
};
```

**La surface exacte du J2** — la plus petite que le croisement d'exhaustivité puisse
discriminer, et pas une propriété de plus :

- `property_names()` : `nodeType`, `nodeName`, `parentNode`, `firstChild`, `nextSibling`
  (lecture seule) ; `textContent` (lecture **et** écriture, par `Mutation::set_data`).
- `method_names()` : `getAttribute`, `setAttribute`, `appendChild`, `removeChild`,
  `createElement` (sur le Document), `write` (sur le Document → `write_`).

---

## 12. Ce que le J2 branche, et les orphelines du J1 qu'il retire

1. **Le clic sur `a[href]`** (décision 4). Chemin complet, entièrement exprimable avec
   l'existant : `MouseIn{action = Press, x, y}` (`wire.hpp:55-56`, et
   `MouseAction::Press == 0`, vérifié à `input/events.hpp:53`) →
   `Page::link_at(x, y, st.scroll)` → `loader_.start()`. **La branche `Press` de `MouseIn`
   n'existe pas aujourd'hui** — `renderer.cpp:365-391` ne traite que `WheelUp`/`WheelDown`,
   vérifié : c'est un appelant de production neuf, **sans un octet de protocole en plus**.

   `Page` gagne **une** virtuelle, écrite pour que `apps/browser` reste ignorant du DOM
   (l'arête `apps/browser → web/engine` est interdite) :

   ```cpp
   // L'URL du lien sous cette cellule, DÉJÀ RÉSOLUE contre la base du document,
   // ou nullopt. PlainTextPage rend toujours nullopt.
   //
   // ⚠️ RÉSOLUE ICI, ET PAS CHEZ L'APPELANT : la base est Document::base_url(),
   // et RendererCore ne voit pas le DOM -- il ne tient que TabState::current_url,
   // qui est l'URL DEMANDÉE. Les deux sont égales au J2 (aucune redirection) et
   // DIVERGENT au J5a, où la base doit être l'URL FINALE. Résoudre chez
   // l'appelant marcherait aujourd'hui et obligerait à corriger CHAQUE site de
   // résolution le jour où les redirections arrivent.
   //
   // ⚠️ MÊME `uint32_t scroll` QUE paint() ET source_at(), ET POUR LA MÊME
   // RAISON : un uint16_t y aurait reproduit le rebouclage silencieux au-delà de
   // la rangée 65 535 que la revue finale du J1 a corrigé (page.hpp:54-62).
   [[nodiscard]] virtual std::optional<Url> link_at(
       uint16_t x, uint16_t y, uint32_t scroll) const = 0;
   ```

   `HtmlPage::link_at()` fait exactement trois choses : `list_.node_at(x, scroll + y)`,
   puis **remonter `Document::parent()`** jusqu'au premier ancêtre portant un `href` — c'est
   ce qui rend cliquable le `<strong>` à l'intérieur d'un `<a>` —, puis
   `parse_url(*href, &doc_.base_url())`. `page.hpp` gagne un `#include "web/url/url.hpp"` :
   `web/engine → web/url` est une arête autorisée, et `Url` était déjà dans le vocabulaire de
   `RendererCore`.

2. **Le défilement de fragment.** `Url::has_fragment` / `Url::fragment` (`url.hpp:15,26`)
   n'ont **aucun lecteur dans tout le dépôt** — vérifié. Le J2 leur en donne un :
   `file:///p.html#section` et `<a href="#section">` → `Document::element_by_id()` →
   `Document::span()` → la première rangée de la liste dont le décalage source atteint
   celui-là → `st.scroll`. **Ouvrir `#s` peint une autre fenêtre qu'ouvrir sans**, ce qui rend
   la propriété observable d'un seul geste. Fragment introuvable : `scroll = 0`, jamais une
   page vide.

   ⚠️ **Un lien qui ne diffère de l'URL courante QUE par son fragment ne recharge rien** : il
   défile, et il empile une entrée d'historique. Sans cette règle, chaque `<a href="#haut">`
   d'une table des matières relance un `Loader::start()`, remet `st.scroll` à zéro dans
   `apply_response()` (`renderer.cpp:225`) **avant** que le fragment ne soit appliqué, et
   reconstruit tout l'arbre — un aller-retour complet pour un déplacement de curseur.

3. **L'historique.** Deux messages `ToEngine` neufs, et **trois sites morts de l'App qui
   disparaissent** :

   ```cpp
   struct HistoryBack    { TabId tab = 0; };
   struct HistoryForward { TabId tab = 0; };
   using ToEngine = std::variant<Open, Close, Navigate, Viewport, KeyIn, MouseIn,
                                 Credit, Stop, HistoryBack, HistoryForward>;
   ```

   **Deux structs plutôt qu'un `HistoryGo{int32_t delta}`** : le `delta` n'aurait que ±1 comme
   producteur, et un intervalle inatteignable est la même faute en plus petit.

   Producteurs déjà écrits et **morts depuis le J1**, vérifiés un par un :
   `urlbar.cpp:159-160` (`Hit::Back`/`Hit::Forward`) → `browser.cpp:458-462` ;
   `browser.cpp:363` (`Alt+←/→`) ; `browser.cpp:499-500` et `:552-554` (menu contextuel).
   Consommateur : une pile par onglet dans `TabState`, alimentée par `Navigate` **et** par
   l'activation d'un `<a href>`. **Trois commentaires « l'historique arrive au J7 »
   disparaissent** ; le quatrième, `urlbar.cpp:93`, perd sa clause.

4. **Un lecteur pour `Response::mime`** et **un écrivain pour `Response::charset`**
   (`loader.hpp:30-31`) — §5.2.

5. **Un `<title>` réel dans `Status`**, à la place de la constante `"Navigateur"`
   (`renderer.cpp:492`).

---

## 13. Erreurs

| Panne | Réponse |
|---|---|
| `resp.mime` n'est pas `text/html` | `PlainTextPage`, comme au J1 |
| `charset` absent ou étiquette inconnue | UTF-8, le défaut déclaré du §6 |
| Deux `<meta charset>` contradictoires au-delà du pré-balayage | Un seul redémarrage par document (`restarted_`) ; le second est ignoré — sinon le moteur oscille indéfiniment et `Interrupt` ne peut pas couper une boucle qui progresse |
| Octets mal formés pour l'encodage courant | `U+FFFD`, jamais un refus : une page à demi lisible bat une page absente |
| `kMaxNodes` atteint | `create_*` rend `kNullNode`, `insert_before` refuse, le sous-arbre devient une suite de non-opérations ; l'analyse se termine **proprement** sur un document tronqué |
| `Loader::kMaxFileBytes` dépassé | Inchangé depuis le J1 : erreur nommée, page qui le dit |
| Balise fermante sans ouvrante | Jetée sans bruit — récupération WHATWG, jamais rapportée (§2, dernière ligne) |
| `<script>` rencontré | Suspension **réelle**, `resume_after_script()`, rangée `⟨script ignoré⟩` dans la page |
| `pump()` appelée pendant une suspension | `AwaitingScript` **sans consommer un octet**, `reentry_refusals_` incrémenté — un gel silencieux devient visible |
| `Stop` pendant l'analyse ou la reconstruction | `Halt::Stopped`, `needs_layout` reste vrai, la reprise **repart où elle s'est arrêtée** |
| Clic sur une cellule sans nœud, ou sur un nœud sans `href` | `link_at()` rend `nullopt` ; rien ne se passe |
| `href` non analysable contre la base | Page « URL invalide : … », exactement comme la branche `Navigate` du J1 (`renderer.cpp:305`) |
| Fragment introuvable | `scroll = 0` ; jamais une page vide |
| `HistoryBack` sur une pile vide | Ignoré ; le bouton reste dessiné — l'App n'a pas d'état grisé au J2 |
| `document.write` hors analyse (J3) | `WriteOutcome::NoInsertionPoint` → `document.open()` implicite, à écrire au J3 |
| `kMaxWrittenBytes` franchi (J3) | `WriteOutcome::Quota` ; l'écriture est ignorée, l'analyse continue |

---

## 14. Hors périmètre du HTML et du DOM — le §16 que le maître n'écrit pas

Le §16 du document maître s'intitule « Hors périmètre, dit une fois ». **Il ne parle que de
réseau et de crypto** — révocation, TLS 1.2, 0-RTT, `nameConstraints`, HTTP/2, DNSSEC, le CN —
et **pas un mot du HTML ni du DOM**. C'est donc à cette spec d'écrire le sien, et de dire pour
chaque ligne si elle est **exclue définitivement** ou **reportée à un jalon nommé**.

### 14.1 Exclu définitivement

| Ce qui n'arrivera pas | Pourquoi |
|---|---|
| **Le canal des ~60 codes d'erreur d'analyse WHATWG** | Le tokeniseur implémente **chaque récupération** ; il n'en **rapporte** aucune. Un `std::vector<ParseError>` non borné dans le corps chaud serait à la fois de la surface morte **et** un défaut de ressource sur une page hostile. Aucun jalon n'en a besoin : un navigateur ne montre pas ses erreurs d'analyse |
| **Les attributs d'une balise fermante** (`EndTagToken::attrs`, `::self_closing`) | Erreur d'analyse selon la norme, et **jetés** par la norme elle-même. Aucun jalon ne les lit |
| **XML / XHTML, `application/xhtml+xml`** | Ce projet n'écrira jamais deux analyseurs de balisage. Un `.xhtml` servi en `text/html` est analysé en HTML, ce qui est le comportement de tous les navigateurs |
| **`:hover`** | Décision fermée au §12 du maître, chiffrée : sous le mode souris 1002, `Motion` n'arrive que bouton enfoncé ; `?1003h` coûterait 80 réveils du démon par traversée d'écran et serait posé pour **toute la session**, donc pour les terminaux de toutes les autres fenêtres. **Ne pas construire l'échappatoire** |
| **`<iframe>`, `<object>`, `<embed>`, `<template>`, Shadow DOM, Custom Elements** | **Rien dans la feuille de route du maître ne les prévoit : il n'y a pas de jalon à nommer, donc ce n'est pas un report.** Les rouvrir serait une décision d'utilisateur, jamais un ajout en passant |
| **Un moteur d'expressions minimal pour donner un appelant à `HostObject`** | Un interprète bâclé fige des choix de représentation de valeur que le vrai `web/js` devra défaire. L'appelant du J2 est le croisement d'exhaustivité (O5) |

### 14.2 Reporté à un jalon nommé

| Ce qui manque au J2 | Jalon | Ce qui le déclenche |
|---|---|---|
| Les **23 modes d'insertion**, l'**algorithme d'adoption**, la **liste des éléments de mise en forme actifs**, le **foster parenting** | **J5a** | L'arrivée de vraies pages, mal formées. Le `TreeBuilder` est écrit pour être **remplacé**, pas étendu |
| Le **contenu étranger** (SVG, MathML), les **espaces de noms** — donc `create_element()` **changera de signature** — et les **trois états `CdataSection*`** | **J5a** pour l'ANALYSE, **J6** pour la peinture | Le premier `<svg>` réel. C'est la seule signature de ce document dont on prédit ici qu'elle changera, et c'est dit maintenant |
| `<table>`, `<tr>`, `<td>`, `<thead>`, `<caption>` | **J4** | `web/layout`. Un tableau sans colonnes se lit comme un texte **faux** — pire que rien |
| `<form>`, `<input>`, `<select>`, `<button>`, `<label>`, la soumission | **J7** | Le §13 du maître : « Formulaires, événements, `fetch`, historique, sélection » |
| `<img>`, `<canvas>`, `<video>` — analysés et insérés, **ne peignent rien** | **J6** | `web/image` et les demi-blocs |
| `<script src>` — l'attribut est **porté** dans `PendingScript::src`, jamais suivi | **J5a** | Le réseau. L'omettre ferait qu'un `<script src>` serait indistinguable d'un `<script>` vide : un silence là où la doctrine exige un refus nommé |
| `<style>` et `<link rel=stylesheet>` — le contenu est tokenisé en RAWTEXT puis **jeté** | **J4** | `web/css` |
| `<base href>` — `Document::base_url()` existe, l'élément ne l'écrit pas | **J4** | La cascade et la résolution d'URL des ressources |
| Le **mode quirks** — les trois champs du DOCTYPE sont posés et lisibles, personne ne les lit | **J4** | La cascade |
| `getElementsByTagName`, `classList`, `innerHTML`, les événements DOM | **J3** (bind) | `web/js`. `querySelector` attend en plus les sélecteurs de `web/css` (**J4**) |
| Les **encodages hérités** : ~40 tables d'index (Shift_JIS, EUC-JP, Big5, GBK, EUC-KR, KOI8, les ISO-8859-*) | **satellite déclaré**, exigible au **J5a** | De la donnée pure (§15.4 du maître), convertie hors ligne par `tools/vecteurs.py`. Démarrable dès aujourd'hui, en parallèle |
| **`Document::last_modified()` par nœud, et son champ `modified`** — décision 7 | **J4** | L'invalidation par nœud. 8 octets par nœud, jusqu'à 8 Mio au plafond, pour un consommateur qui n'arrive qu'au J4 ; sur une **feuille**, `subtree_modified()` **est** déjà la réponse. L'ajouter alors est un champ, une ligne dans `touch()`, un accesseur — un **ajout**, au sens du critère (a) |
| La **normalisation NFC** et les grappes de graphèmes | **J4** | §9 du maître : la NFC se fait « à la mise en forme ». Au J2 le texte décodé est peint tel quel et `char_width` rend déjà 0 sur les marques combinantes |
| La **sélection** et la copie (`text_in_range`/`source_at` ont enfin une implémentation, pas un appelant) | **J4** au plus tôt | §17.2 du maître : le bureau possède la sélection, le démon fabrique l'OSC 52 |

---

## 15. Ce qui est livré sans appelant, et ce qui est coupé

> ⚠️ **`tools/balayage.py` NE VERRA RIEN DE CETTE LISTE.** Il indexe **par nom NU**, sans portée
> (`decls.setdefault(name, …)`, `tools/balayage.py:203`) : `next`, `append`, `close`, `pos`,
> `peek`, `remove`, `destroy`, `get`, `set`, `write`, `state`, `data`, `parent`, `span`,
> `title` ont **tous** des homonymes appelés ailleurs dans `src/`. C'est l'angle mort déjà
> documenté trois fois dans le code du J1 (`page.hpp:37-45`, `loader.hpp:61-65`, `:77-81`).
> **Ne pas lire son silence comme une preuve d'appelant.**

Chaque entrée porte, **sur place**, le gabarit de `page.hpp:77-100` : le futur appelant nommé
avec son fichier, l'argument structurel qui interdit de la différer, et **l'exigence explicite
de retirer le paragraphe** le jour où l'appelant existe.

### 15.1 Les treize entrées

| # | Ce qui reste éteint | Futur appelant | Pourquoi indifférable |
|---|---|---|---|
| 1 | `InputStream::write_at_insertion_point()`, `push/pop_insertion_point()`, `has_insertion_point()`, la branche `at < buf_.size()` d'`insert_at()`, `kMaxWrittenBytes`, `written_` | `DomHost` → `HtmlParser::document_write()`, **J3** | C'est ce qui DÉCIDE la représentation du tampon. Tampon plat + point d'insertion ⇒ théorème de stabilité ⇒ `SourcePos{size_t}` (figé au J1) survit. La reporter, c'est écrire le tokeniseur contre un `string_view` immuable puis découvrir au J3 qu'une insertion invalide chaque `SourceSpan` et chaque `col_source` — donc réécrire `SourcePos`, donc `Page`, donc `renderer.cpp`, donc la sélection |
| 2 | `HtmlParser::document_write()`, `dom::WriteOutcome` | idem | Porte le retour **ternaire** (`NoInsertionPoint` = `document.open()`), impossible à rétablir après coup sans toucher chaque liaison |
| 3 | `DomHost::set_write_hook()` | `HtmlPage`, **J3** | Seul point du J2 qui matérialise l'interdiction `web/dom → web/html` comme une **décision** plutôt qu'un accident |
| 4 | Les 5 virtuelles de `HostObject`, `DomHost`, `HostValue`, `HostStatus` | `web/bind` → `js::Interpreter`, **J3** | **L'orpheline assumée du jalon**, nommée au §13 du maître, et la raison même pour laquelle *JS passe avant CSS*. La différer, c'est concevoir la surface publique du DOM contre les seuls besoins du constructeur d'arbre — qui n'a besoin d'**aucun** des trois verbes. ⚠️ **Aucun garde du compilateur ne les couvre** (ce sont des virtuelles) : leur filet est O5, pas `-Wswitch` |
| 5 | `Mutation::set_data()` | `DomHost::set_property(n, "textContent")`, **lui-même éteint** | **ORPHELINE EN CHAÎNE, et il faut le dire ainsi.** Le constructeur d'arbre n'utilise qu'`append_data`. Sans elle, `DomHost` n'a **aucune** propriété écrivable, `NotWritable` n'est jamais rendu, et la propriété fuzzée n° 2 d'O5 ne discrimine plus rien |
| 6 | `Mutation::destroy()` | ramasse-miettes de `web/bind`, **J3** | SEULE opération qui recycle un créneau, donc **la seule qui donne un sens à `NodeId::gen`**. Sans elle, `gen` ne dépasse jamais 1 et le rejet de poignée périmée n'est **jamais** exercé — le J3 découvrirait le pire mode d'échec du DOM en production plutôt qu'au fuzz |
| 7 | La branche `before != kNullNode` d'`insert_before()` | `DomHost` (`insertBefore`), **J3** ; foster parenting, **J5a** | **Pas une méthode : une VALEUR DE PARAMÈTRE.** Coût d'entretien nul, et c'est tout l'intérêt d'une primitive unique. Sa vérification de cycle et ses cas, eux, ne sont pas éteints |
| 8 | La branche « dépiler un nœud MORT » de `TreeBuilder::revalidate_open_elements()` | un script qui retire un élément ouvert, **J3** | La méthode **est** appelée au J2 (reprise de script, redémarrage d'encodage) ; seule sa branche discriminante est éteinte. Dit ici plutôt que compté comme vivant |
| 9 | La branche `Yield::NeedInput` / `ParseStatus::NeedInput` **en tant que frontière de RÉSEAU** | `web/http` en tronçons, **J5a** | Différence entre « le tokeniseur POSSÈDE le document » et « il possède un CURSEUR dans un flux qui grandit ». ⚠️ **Mitigation réelle et forte** : `kFeedSlice` la produit **en production, sur chaque page**, et le harnais O1 des milliers de fois par exécution |
| 10 | `PendingScript::src` (toujours vide) | `<script src>`, **J5a** | L'omettre ferait que le J2 **ignore** l'attribut au lieu de le **porter**, et un `<script src>` deviendrait indistinguable d'un `<script>` vide — un silence là où la doctrine du module exige un refus nommé |
| 11 | `DoctypeToken::public_id` / `system_id` / `force_quirks`, et leurs accesseurs sur `Document` | mode quirks de la cascade, **J4** | Résultats de la **récupération d'erreur** du tokeniseur, produits par sept états. Ne pas les poser, c'est ne pas écrire ces sept transitions — et rien ne les redemandera au J4. ⚠️ **Ils sont VÉRIFIÉS sans être lus** : l'oracle naïf O4 les compare. ⚠️ **Et `Document` DOIT exposer leurs accesseurs**, sinon c'est de la mémoire en écriture seule — un défaut pire qu'une méthode sans appelant |
| 12 | `PendingScript::element` — le `NodeId` du `<script>` déjà inséré | `bind::run_script()` → `document.currentScript` et le nœud sous lequel `document.write` réinsère, **J3** | **NOUVELLE, et elle vient de la décision 5.** La boucle du J2 lit `pending_script().text.size()` et `.offset` pour compter, mais **jamais `element`**. Ne pas le poser, c'est faire du `TreeBuilder` un producteur qui **oublie où** le script était, et le J3 devrait re-remonter la pile d'éléments ouverts — laquelle a déjà été revalidée entre-temps. L'information n'existe qu'au moment où le script est rencontré |
| 13 | `Page::text_in_range()` / `source_at()` (héritées du J1), **et leurs implémentations** `DisplayList::text_in_range()` / `source_at()` | la sélection, **J4** au plus tôt | **HÉRITÉES**, pas neuves (`page.hpp:73-115`). ⚠️ **Leur paragraphe doit être RÉÉCRIT, jamais recopié** : au J1 il disait « c'est la contrainte qui force la mise en page à conserver la correspondance rangée→décalage » ; au J2 il doit dire « c'est la contrainte qui force la LISTE D'AFFICHAGE à porter `col_source` par segment ». Un paragraphe recopié tel quel serait **faux**, et ce dépôt a déjà payé qu'un constat durcit quand on le recopie |

**Treize entrées, dont une héritée, trois qui sont des branches et non des méthodes, et deux
qui sont des champs.**

⚠️ **Et ce ne sont pas les treize de la conception.** Celle-ci en listait treize aussi, mais
son entrée n° 12 était `Document::last_modified()` : la **décision 7 la coupe**, elle n'est
donc plus déclarée, elle n'est plus écrite. Sa place est prise par `PendingScript::element`,
que la conception avait fondue dans le n° 10 en supposant que la boucle du J2 lisait
`pending_script()` — ce que le corps qu'elle écrivait ne faisait pas. **Treize, donc, mais pas
les mêmes treize**, et le plan du J2 doit **recompter cet inventaire à sa clôture**, contre un
retrait connu.

### 15.2 Les sept coupées pendant la conception, et les trois coupées par l'utilisateur

« Livrable sans appelant » n'est **pas un permis**. Ce qui suit a été écrit, puis retiré — et
c'est un **résultat du jalon**, pas un détail de rédaction : sept propositions sur les quatre
coutures se sont révélées être de la surface morte au moment où on leur a demandé le nom du
test qui les tue.

| Coupé | Pourquoi couper valait mieux que déclarer |
|---|---|
| `Mutation::remove_attribute()` | Deux lignes, **aucun contrat propre** : ni cycle, ni détachement, ni ordre. Une orpheline déclarée coûte un paragraphe à entretenir et à retirer ; celle-ci ne coûte rien à écrire au J3 **avec** son appelant |
| `Document::previous_sibling()` / `last_child()` / `child_count()` / `attrs()` | **Les champs sous-jacents sont stockés** (`last`, `prev`, l'ordre des attributs) — c'est eux qui auraient coûté une réécriture. Un accesseur est un **ajout d'une ligne** : il tombe du mauvais côté du critère (a) |
| `Yield::Suspended` | Dans une machine **à tirer**, c'est l'APPELANT qui cesse de tirer. Une valeur « je me suis suspendu » n'aurait **aucun producteur**, ni au J2 ni au J3 : le défaut signature au format énumération, et `-Wswitch` en aurait fait une branche morte permanente chez **chaque** appelant |
| `HostStatus::NotCallable` | `call_method()` sur un nom inconnu rend `NoSuchProperty`, qui dit la même chose. Une septième valeur aurait obligé chaque `switch` futur à une branche que rien ne produit |
| `Tokenizer::state()` nu → `state_for_tests()` | Un `state()` nu aurait échappé aux **deux** passages de `balayage.py` — comme `vt::Parser::state()` y échappe aujourd'hui. Le suffixe le rend visible au second passage, celui qui signale une API `_for_tests` que plus aucun test n'appelle |
| `EndTagToken::attrs` et `::self_closing` | **Aucun jalon ne les lit** : les attributs d'une balise fermante sont une erreur d'analyse et la norme les jette |
| Le canal des ~60 codes d'erreur WHATWG | À la fois de la **surface morte** et un **défaut de ressource** : un `std::vector<ParseError>` non borné dans le corps chaud, sur une page hostile. C'est ce que « WHATWG complet » veut dire ici, et l'en-tête du tokeniseur doit l'écrire |

Et **trois de plus, coupées par les décisions de l'utilisateur** — comptées à part parce
qu'elles ne viennent pas du même filtre :

| Coupé | Décision | Ce que ça change |
|---|---|---|
| Les trois états `CdataSection*` | **6** | Le tokeniseur est « complet **sauf** ces trois états », et la spec l'écrit ainsi (§7.2) plutôt que de laisser croire à une conformité totale |
| `Document::last_modified()` **et son champ `modified`** | **7** | 8 Mio au plafond, économisés. ⚠️ **Conséquence à payer dans `tests/` :** l'oracle naïf O4 ne peut plus lire les dates par nœud ; il tient sa **propre** table de dates directes, dans le fichier de test. C'est d'ailleurs plus juste — l'implémentation scolaire ne doit rien emprunter à celle qu'elle vérifie (§16.1, O4) |
| Les ~40 tables d'index d'encodages hérités | **3** | Satellite déclaré, exigible au J5a (§14.2) |

### 15.3 `tools/atteignabilite.py` : le J2 le crée, et le report tombe

⚠️ **Vérifié : le fichier n'existe pas.** Le §15.2 du maître s'intitule « l'outil qui manque », et
`docs/REPRISE-NAVIGATEUR.md:291` a différé sa création « en attendant un second satellite de
`src/web/`, `balayage.py` + `couches.py` suffisent tant qu'il n'y en a qu'un ».

**Le J2 ajoute quatre modules** — `web/text`, `web/dom`, `web/html`, `web/paint` (le §13 du
maître en nommait trois ; la décision 2 fait le quatrième). **La condition de report tombe, et
elle tombe largement.** Sans lui, **treize orphelines déclarées n'ont pour filet que treize
paragraphes** — exactement l'état qui a caché vingt-quatre défauts (§9 bis de `REPRISE.md`),
dont celui qui a rendu `vim` inutilisable avec 732 tests au vert (`InputParser::timeout()`,
`REPRISE.md:1467`).

Il est donc la **tâche 0** du plan, avec le reste des filets, et il porte les trois disciplines
que le maître lui impose :

- **Vérification par l'éditeur de liens** : build de côté dans **`/var/tmp`** (jamais `/tmp`,
  tmpfs de 2,7 Go), `-ffunction-sections -fdata-sections -Wl,--gc-sections
  -Wl,--print-gc-sections`, puis filtrage des sections jetées appartenant à `src/web/`.
- ⚠️ **Lier `termos`, JAMAIS `termos_tests`.** Lier le binaire de test garde tout vivant —
  c'est précisément l'illusion qui a caché vingt-quatre défauts.
- ⚠️ **L'éprouver contre une réponse connue AVANT de le croire** : `git archive` du commit qui a
  retiré une orpheline connue, puis vérifier qu'elle ressort. `balayage.py` a menti **deux
  fois** ; un outil de vérification qu'on n'éprouve pas dérive. Angles morts à écrire dans la
  docstring : les virtuelles, tout ce dont on prend l'adresse, `[[gnu::used]]`, LTO.

⚠️ **Et ce qu'il ne pourra pas voir, à écrire dans la même docstring** : les **cinq virtuelles
de `HostObject`** sont référencées par la vtable de `DomHost` même si personne ne les appelle.
L'orpheline n° 4 — la plus grosse du jalon — **est hors de sa portée**. Son filet reste O5.

---

## 16. Tests

### 16.1 Les cinq oracles — chacun tue quelque chose

**O1 — ORDONNANCEMENT.** Le **même** tokeniseur, piloté avec des découpages d'entrée
différents et des points d'arrêt différents, rend un flux de jetons **identique**. Trois axes
croisés : découpage des `append()` (une tranche / N tranches aléatoires / **un octet par
tranche**), interruption (`Interrupt` armée à la k-ième consultation puis reprise), compaction
(`kCompactAt` abaissé sous test). *Ce qu'il tue* : tout état laissé dans une variable locale à
travers un `return` — le défaut qu'un tokeniseur suspendable **invente** — et toute comparaison
multi-octets qui ne lit pas `closed()`. **Aucune seconde implémentation ne peut le remplacer** :
la propriété n'est pas « quel flux » mais « le même flux quel que soit le calendrier ».
**À écrire AVANT le tokeniseur.**

**O2 — INSERTION.** Pour tout document `D` contenant un `<script>` à la position `s`, et toute
chaîne **NON VIDE** `B` : **alimenter `D` EN ENTIER** — donc la queue après `s` est déjà en
tampon et non consommée — tokeniser jusqu'à `AwaitingScript`, écrire `B` au point d'insertion,
reprendre. Le flux de jetons doit être identique **en valeurs** à celui d'une tokenisation d'un
seul bloc de `D[0,s) + B + D[s,·)`. Les décalages diffèrent par la règle déclarée (les octets
insérés héritent du décalage du point d'insertion), et **cette différence est assertée**, pas
ignorée.

> ⚠️ **Les deux formes dégénérées, nommées pour ne pas être réinventées.** Un axe d'insertion à
> **chaîne vide** est passé intégralement par `write_at_insertion_point(std::string_view) {}` —
> corps vide. Et une insertion qui tombe toujours à `buf_.size()` est un `append` nu, donc
> jamais un `memmove` de queue. Parade **mécanique** : le fuzzeur rapporte la statistique
> `at < buf_.size()`, et **un lot où ce compteur reste à zéro ÉCHOUE** — il ne passe pas.
> `kCompactAt` est abaissé pour qu'une compaction ait lieu **pendant qu'une insertion est
> vivante** : c'est le seul chemin qui exerce le rebasage de `insertion_points_`.

Plus deux lois algébriques, gratuites : **concaténation** — `write("A"); write("B")` ≡
`write("AB")` ; et **ordre** — `write("<b>"); write("gras")` produit « <b>gras », **jamais
« gras<b> »**, la faute que deux des trois conceptions ont commise.

**O3 — PARTITION.** La concaténation des étendues source des jetons, dans l'ordre, est
exactement `[0, taille)` : `tok[0].offset == 0`, `tok[i].end == tok[i+1].offset`,
`tok.back().end == doc.size()`. Une seule assertion, et c'est elle qui rend les décalages
dignes de confiance pour `text_in_range()`. *Ce qu'elle tue* : la compaction qui oublie de
rebaser. Sous insertion elle dégrade en « non décroissante », qui reste assertable — **et cette
dégradation est exercée**, grâce à O2 réparé.

**O4 — MARQUE DE SALETÉ, rapide contre scolaire.** Seconde implémentation **dans le fichier de
test** : elle tient sa **propre** table `NodeId → date de modification directe`, alimentée par
le scénario, et recalcule `subtree_modified` par un parcours **complet** du sous-arbre, sans
aucun arrêt anticipé. ⚠️ **Elle n'emprunte rien au `Document`** — c'est ce que la coupe du champ
`modified` (décision 7) impose, et c'est plus juste ainsi : une implémentation scolaire qui lit
les champs de celle qu'elle vérifie s'accorde avec elle par construction. **Trois assertions, et
il faut les trois :**

1. `naive(n) == doc.subtree_modified(n)` pour tout `n` — **exact, jamais conservateur**.
2. Après une mutation sur `n` : les nœuds dont `subtree == revision()` sont **exactement** `n`
   et ses ancêtres, et `propagation_steps_for_tests() == profondeur(n)`.
   ⚠️ **Sans cette borne de FINESSE, une implémentation qui marque TOUT passe la première** —
   c'est-à-dire un test qui n'assère rien, le défaut le plus cher du projet.
3. `remove(c)` marque **l'ancien parent** et **pas** `c`.
   ⚠️ **Et l'assertion 3 ne suffit pas seule** : le discriminant réel est **différentiel de bout
   en bout** — liste d'affichage pilotée par la marque **contre** reconstruction complète,
   comparées ligne pour ligne, sur une séquence de mutations aléatoires à graine fixe.

**O5 — EXHAUSTIVITÉ DE L'OBJET HÔTE, DANS LES DEUX SENS.** Pour tout nom rendu par
`property_names(self)`, `get_property()` répond `Ok` ; pour tout nom qui n'y est **pas** (tirés
au hasard), il répond `NoSuchProperty`. Idem `method_names()`/`call_method()`. Plus trois
propriétés : *écrivabilité déclarée* (tout nom déclaré rend `Ok` ou `NotWritable`, jamais
`NoSuchProperty` — un lecteur branché sans écrivain se signale) ; *aller-retour* (`set` puis
`get` rend la valeur) ; *poignées périmées* (toute poignée détruite rend `StaleHandle` dans les
trois verbes, **sous ASan**).
⚠️ **Plus le différentiel, qui est gratuit parce que la seconde implémentation existe déjà** :
`get_property(n, "firstChild")` ≡ `Document::first_child(n)` ; `nodeName` ≡ `local_name(n)`
majusculé ; `call_method(n, "appendChild", {c})` produit le même arbre sérialisé que
`Mutation::insert_before(n, c, kNullNode)`. **Sans lui, la moitié des propriétés n'a pour tout
oracle que « rend `Ok` ».**

**Et le rejeu de la porte** : un `MutationSink` de test enregistre l'**opération complète** ;
rejouer ce journal dans un `Document` neuf doit produire un arbre **structurellement
identique** (`serialize_tree()`, sérialisation canonique du fichier de test). **Si une écriture
passe ailleurs que par la porte, le rejeu diverge.**

### 16.2 Les familles

1. **Unitaires purs** : `encoding_from_label` sur les étiquettes de la norme (dont
   `iso-8859-1` → windows-1252) ; le décodeur sur une séquence UTF-8 coupée à chaque octet ;
   `decide()` sur les quatre chemins (BOM > transport > `<meta>` > défaut) ; `insert_before`
   sur les cinq refus ; `element_by_id` premier-arrivé ; `link_at` sur chaque colonne d'une
   ancre ; le repliement de chaque élément du §10.3 à toutes les largeurs, plancher compris.

2. **La répétition générale du J3, au J2, sans interprète** — `tests/test_web_reentrance.cpp` :

   ```
   1. HtmlPage charge « <p>a<script>W</script>b</p> »
   2. layout() -> AwaitingScript, pending_script().text == "W"
   3. le cas appelle DomHost::call_method(doc.root(), "write", {HostValue{"<b>ins</b>"}})
         -> write_ -> HtmlParser::document_write("<b>ins</b>") -> Written
   4. resume_after_script() ; layout() -> Halt::Done
   5. l'arbre contient <p>a<b>ins</b>b</p>
   6. les étendues source de « a » et du <p> sont INCHANGÉES (le théorème, §4.6)
   7. la marque a rendu périmé le bloc du <p>, et LUI SEUL
   8. la liste rend « a ins b » par text_in_range()
   ```

   > ⚠️ **CE QU'ELLE NE PROUVE PAS, ET IL FAUT L'ÉCRIRE LÀ OÙ ELLE VIT** : elle prouve que les
   > quatre coutures **composent** ; elle ne prouve à aucun moment qu'un **appelant de
   > production** existe, et rien au J2 ne le prouvera. C'est le défaut n° 10 du §9 bis de
   > `REPRISE.md`, assumé, et c'est la raison même pour laquelle JS passe avant CSS.
   > ⚠️ **Et elle est structurellement aveugle à deux choses** : elle ne met en page qu'une
   > fois, à `cols` constant (donc elle ne remplace pas
   > `web_paint_reading_mode_a_width_change_rebuilds_every_block`), et elle n'a qu'un bloc et
   > qu'une écriture (donc elle ne remplace pas O2).

3. **Fuzz de parseur**, forme éprouvée du dépôt : `tests/test_web_html_fuzz.cpp`, mutateur
   conscient de la structure, `Rng` xorshift64*, **jamais `rand()` ni l'horloge**, itérations
   bornées dans la suite normale et `TERMOS_FUZZ_ITERS=1000000` à la demande. **Un échec se
   rejoue depuis sa seule graine.** Invariants du fuzz : aucun plantage, aucune fuite ASan,
   `node_count_for_tests() <= kMaxNodes`, O1 et O3 vérifiés sur **chaque** entrée tirée.

4. **Cas pilotés par fichier** : `tests/vectors/html5lib/*.dat`, format **déjà plat**, parseur
   seul — des milliers de cas gratuits le jour où le DOM existe (§15.4 du maître). ⚠️ **Un test
   piloté par fichier qui ne charge rien passe au vert avec zéro cas** : tout fichier de
   vecteurs commence par `REQUIRE(cases.size() >= N)`, **N en dur**. ⚠️ Et le sous-ensemble
   chargé est **déclaré** : les cas qui exigent l'algorithme d'adoption, le foster parenting ou
   le contenu étranger sont dans une liste d'exclusion **nommée**, avec le jalon qui les
   rouvrira — jamais silencieusement écartés.

5. **Bout en bout, dans le vrai moteur** : `tools/verif_navigateur.py` étendu — démon neuf,
   ouvrir le navigateur **par un clic** dans le menu, naviguer vers un `.html` déposé sur le
   disque, `screen()` la trame, et chercher le texte dans la **grille rejouée**, jamais dans le
   flux brut : *une trame n'a pas de retours à la ligne, elle positionne le curseur*. Puis
   cliquer un lien, vérifier que l'URL de la barre a changé, et revenir par `<`.

6. **Goldens** : quatre à huit documents `.html` en 60×20, profil de bordures ASCII, la couche
   couleur dans un fichier séparé du texte. `UPDATE_GOLDEN=1` **imprime toujours le diff AVANT
   de régénérer**.

### 16.3 Règle de discrimination

Non négociable sur ce jalon :

> **Chaque garde ajoutée a un test qui échoue sans elle**, vérifié en **retirant réellement la
> garde** et en observant l'échec.

Elle vise en particulier : le rebasage de `base_` et de `insertion_points_` dans
`compact()` ; le `restarted_` du redémarrage d'encodage ; le `built_at_cols` du bloc ; le
`(h != Halt::Done)` de `renderer.cpp` ; le refus de `kNullNode` dans `insert_before()`. **Une
garde qu'aucun test ne discrimine doit être déclarée telle dans le rapport de tâche, jamais
couverte par un test complaisant.**

Corollaire mesuré sur ce dépôt : un test censé discriminer est exécuté **10 à 20 fois** contre
le code d'avant, jamais une seule — une exécution unique ne distingue pas « discriminant » de
« discriminant une fois sur deux ».

### 16.4 Rappels du harnais qui vont mordre ici

- ⚠️ **Le glob de `tests/` n'est PAS récursif** (`CMakeLists.txt:26`, vérifié) : un
  `tests/web/test_dom.cpp` serait ignoré **en silence**, la suite resterait verte, et le test
  n'existerait pas. **Tout à plat** : `tests/test_web_dom.cpp`, `test_web_html.cpp`,
  `test_web_html_fuzz.cpp`, `test_web_text.cpp`, `test_web_paint.cpp`, `test_web_host.cpp`,
  `test_web_reentrance.cpp`.
- ⚠️ **Zéro constructeur global non trivial sous `src/web/`** (`CMakeLists.txt:17` globe `src/`
  en **récursif** dans `sshos_core`, donc tout ce qui s'y trouve est lié — et exécuté — **dans
  le démon**). Vérifiable : `nm libsshos_core.a | grep _GLOBAL__sub_I_ | grep web`.
- **Préfixe `TEST(web_<module>_…)` obligatoire**, pour que `FILTERS = ["web_dom_"]` soit
  mécanique.
- **`REQUIRE` fait un `return;` nu** : toute libération de fin de fonction est sautée → gardes
  RAII obligatoires.
- **La campagne de mutation ne compile qu'en Release**, donc elle ne verra **pas** les défauts
  de mémoire des poignées. Les cas du DOM tournent sous ASan, et
  `web_dom_a_stale_handle_never_resolves_to_a_recycled_node` doit être écrit **avant** la
  première réutilisation de créneau.
- **Campagnes de mutation dans `/var/tmp`**, jamais `/tmp` (tmpfs de 2,7 Go déjà rempli une
  fois) ; restauration par `copyfile + utime`, **jamais `copy2`** — `copy2` préserve la mtime
  et le binaire testé reste muté.

> **Prédiction utile pour lire les campagnes** : taux de mise à mort proche de 100 % dans le
> tokeniseur (muter une transition **doit** être mordu par O1 et par html5lib), et **bas dans
> `TreeBuilder`** — la récupération d'erreur pragmatique a des branches équivalentes par
> construction. C'est là que les survivantes enseigneront quelque chose.

---

## 17. Ordre de construction

Squelette vertical puis épaisseur, comme au jalon 2 du bureau : la tâche 2 traverse **toute la
pile** dans sa version la plus mince, et chaque tâche suivante laisse un moteur qui fonctionne.
Les questions d'intégration douloureuses — qui possède le point de suspension, qui invalide,
qui convertit les décalages — se paient au premier jour plutôt qu'au dernier. Et **tous les
appelants de production existent dès la tâche 2** : chaque module ultérieur atterrit dans un
chemin d'appel **qui tourne déjà**.

| # | Tâche | Ce qu'on voit à la fin |
|---|---|---|
| 0 | `tools/atteignabilite.py`, **éprouvé contre un retrait connu** ; `couches.py` gagne les onze arêtes du §4.3 et sa table d'en-têtes par arête, `--essai` fabrique une violation de R-C1 | Les deux filets existent **avant** le premier fichier neuf de `src/web/` |
| 1 | `web/engine/halt.hpp` ; `Page::layout()` rend `Halt` ; le correctif de `renderer.cpp:442` ; les 37 sites de `test_web_page.cpp` deviennent des assertions ; **les quatre commentaires « au J4 » corrigés** (§3.2) | Une mise en page interrompue **reprend**. Rouge constaté en armant un `Stop` au milieu d'un document long |
| 2 | **LE SQUELETTE VERTICAL** : `web/text` (UTF-8 seul), `web/dom` (poignée, `Document`, `Mutation`, sans la marque), `web/html` (`InputStream` sans point d'insertion, tokeniseur réduit à `Data`/`TagOpen`/`TagName`/attributs, `TreeBuilder` sans récupération), `web/paint` (`DisplayList`, `p` seul), `make_page()`, la branche de `apply_response()` | **`file:///…/p.html` AFFICHE SES PARAGRAPHES.** `resp.mime` a un lecteur |
| 3 | `web/text` complet : windows-1252, BOM, `decide()`, redémarrage d'encodage ; `Response::charset` écrit par le Loader | Une page windows-1252 se lit ; `remove()`, `clear_children()`, `alive()` ont un appelant |
| 4 | `InputStream` complet : point d'insertion en **pile**, compaction à trois rebasages, quota ; **O1, O2 et O3 écrits ICI, avant le reste du tokeniseur** | Le théorème de stabilité tient sous compaction **et** sous insertion |
| 5 | Le tokeniseur complet : les **77** états, `entities`, les cinq `ContentMode`, le fuzz ; **`kFeedSlice` mesuré** | Flux identique quel que soit le découpage. Le budget de 100 ms tient, **mesuré** |
| 6 | `TreeBuilder` complet : les six règles de récupération, les auto-fermetures, `discovered_encoding()` ; html5lib branché avec sa liste d'exclusion nommée | Un document mal formé produit un arbre |
| 7 | La marque monotone, `propagation_steps_for_tests()`, O4, et l'invalidation de `rebuild()` | Un défilement ne rebâtit **rien** ; une largeur changée rebâtit **tout** |
| 8 | Le mode lecture complet : h1-h6, listes, `blockquote`, `pre`, `hr`, `br`, `em`/`strong`/`code` ; goldens | **La page se LIT** |
| 9 | `<script>` : suspension réelle, `resume_after_script()` sur tous les chemins, la rangée `⟨script ignoré⟩` | Une page à `<script>` suspend, reprend, et le dit à l'écran |
| 10 | `web/dom/host` : `HostValue`, `HostStatus`, `HostObject`, `DomHost`, `set_write_hook()` ; **O5** ; `test_web_reentrance.cpp` | Les quatre coutures **composent** |
| 11 | Le clic sur `a[href]` (branche `Press`), le fragment, `HistoryBack`/`HistoryForward`, le `<title>` réel dans `Status` | **On navigue** dans des pages locales, à la souris. Trois sites morts de l'App disparaissent |
| 12 | Campagne de mutation sur les fichiers du jalon ; **recompte de l'inventaire des treize** contre `atteignabilite.py` et contre un retrait connu ; `verif_navigateur.py` étendu ; bilan | Le jalon complet |

---

## 18. Les questions laissées ouvertes, nommées, avec qui les tranche et quand

Ce ne sont pas des trous : ce sont quatre questions dont la réponse **dépend d'une mesure ou
d'un jalon qui n'existe pas encore**, et qui sont écrites ici pour qu'elles ne soient pas
tranchées par accident dans le premier fichier qui en aurait besoin.

| # | Question ouverte | Qui la tranche, et quand |
|---|---|---|
| 1 | **La valeur de `kFeedSlice`.** Provisoire : **512**, déclarée non mesurée. Trop grande, la production ne traverse aucune reprise au milieu d'un jeton ; trop petite, chaque page paie un coût de tranche inutile | **La mesure de la tâche 5**, protocole de `kMaxFileBytes` : dix passes, quatre formes de document, **minimum ET maximum rapportés séparément**, plus le pire intervalle entre deux consultations d'`Interrupt`. Rapportée dans le rapport de tâche, **jamais** arbitrée à la lecture |
| 2 | **La valeur de `kMaxWrittenBytes`.** Provisoire : **8 Mio**, déclarée non mesurée et non mesurable au J2 — elle borne un coût en O(queue non consommée) **par écriture**, et le J2 n'a aucun producteur d'écriture | **Le J3**, quand `document.write` a un appelant. Même protocole. ⚠️ Elle **ne doit pas être citée comme un fait** d'ici là : le premier relevé de `kMaxFileBytes` avait gravé « 230,0 ms » comme un fait alors que c'était du bruit |
| 3 | **Le sort du mode lecture quand `web/layout` arrive.** Reste-t-il un producteur de `DisplayList` **parallèle** au flux de boîtes, ou devient-il le repli d'un `web/css` qui a rendu les armes ? | **L'auteur de la spec du J4.** Le J2 ne le préempte pas, et c'est pourquoi `Block` porte `owner`, `built_at_revision` et `built_at_cols` — les trois champs d'une boîte de bloc — plutôt qu'une structure propre au mode lecture |
| 4 | **Le débordement horizontal.** Le J2 replie `<pre>` brutalement à la colonne et **ne perd jamais de contenu**. Une barre de défilement horizontale, ou une troncature avec `…`, est une décision qui se prend **avec les tableaux**, pas avant | **L'utilisateur, au J4.** Écrite ici parce que le J2 pose le comportement de repli et qu'il ne faut pas le prendre pour la décision définitive |

Et **un point de calendrier, qui n'est pas un arbitrage** : le format plat et le SHA-256 amont
des ~40 tables d'index d'encodages hérités appartiennent à l'auteur du **satellite** (§14.2),
pas à cette spec. `tools/vecteurs.py` les convertira hors ligne, une fois, comme il le fera
pour `entities.json`.

---

## 19. Ce qui a été affirmé pendant cette conception, et qui était faux

Le format maison finit par cette section. Neuf affirmations ont été corrigées par la relecture
du code ; **quatre d'entre elles changeaient une décision, une signature ou une ligne de
correctif.** Les cinq premières viennent des trois conceptions indépendantes, les quatre
dernières de la relecture faite pour écrire ce document.

| Affirmé | Réel | Conséquence |
|---|---|---|
| « `write("<b>"); write("gras")` sort dans l'ordre » — **deux des trois conceptions** inséraient bêtement à `pos_` sans avancer le point d'insertion | Elles sortaient **« gras<b> »**. La sémantique WHATWG est « insérer juste AVANT le point d'insertion », et **le point avance de `utf8.size()` après l'écriture** | La loi d'**ordre** devient une assertion d'O2, et le commentaire de `write_at_insertion_point()` porte le contre-exemple en toutes lettres |
| « un changement de largeur se pilote en vidant la liste (`list_.clear()`) » | **Écran blanc au premier redimensionnement, en production** : la liste est vidée, aucune marque n'est périmée, `rebuild()` ne produit rien. Et aucun des sept cas de cette conception ne pouvait le voir — tous à `cols` constant | `Block::built_at_cols` — **la moitié qui manquait** — et le cas `web_paint_reading_mode_a_width_change_rebuilds_every_block`. Le J1 avait pourtant `web_page_source_at_survives_a_resize` : la couverture aurait **régressé** |
| « un `Viewport` qui ne change que la hauteur arrive avec un document inchangé, donc le mémo d'époque a un producteur » | **Faux.** `renderer.cpp:322` ne pose `needs_layout` que si la **largeur** a changé, et `run()` ne descend dans la passe de mise en page que sous `if (st.needs_layout && …)` (`:428`). **Une hauteur seule n'atteint jamais `layout()`** | La couture « bits sales » de cette conception n'avait **aucun lecteur** : elle est remplacée par la marque monotone (§9) |
| « `PlainTextPage::layout()` a **cinq** sorties d'interruption » | **Deux** : `page.cpp:282` et `:296`. Les cinq autres consultations de `stopped()` (`:112`, `:155`, `:189`, `:195`, `:230`) sont des `break` dans `wrap_line()`, qui rend `void`, et sont rattrapées par le `return` de `:296` | Le contrat de `Halt` porte sur **deux** points de sortie, et le cas qui les couvre en vise deux, pas cinq |
| « `st.needs_layout = true` sur interruption ferait boucler `run()` à l'infini » — d'où un tri-état `LayoutPhase{Clean, Needed, Abandoned}` | **Faux, et la séquence a été tracée** : `interrupt_->reset()` (`:435`) précède chaque `layout()`, et un `Stop` pompé pendant la mise en page est **aussi empilé dans `inbox_`** (`:242`), donc traité au tour suivant **avant** la passe de mise en page. Il n'y a pas de rond, il y a une reprise | Le tri-état est **retiré** ; `Halt` à deux valeurs suffit (§5.1, §5.3) |
| « `Row` existe déjà et justifie les sous-espaces de noms » | `PlainTextPage::Row` est un type **privé imbriqué** (`page.hpp:139`) : il ne peut collisionner avec rien | Les sous-espaces de noms restent justes ; **leur justification est refaite** sur `Token`/`Node`/`Attribute`/`Segment` et sur les **deux** `Decoder` déjà présents (§4.4) |
| « le correctif porte sur `renderer.cpp:441` » | **C'est 442.** `441` est `clamp_scroll(st)`. Recompté à la main sur le fichier, au commit `dc186ff` | Le correctif de la tâche 1 vise la bonne ligne. Une note de reprise qui cite une ligne fausse envoie corriger la précédente |
| « `make_page()` construit `HtmlPage(resp.body, resp.charset, resp.final_url)` » | **`Response` n'a pas de `final_url`** — `loader.hpp:27-34` porte `id, ok, mime, charset, body, error`, et il n'y a aucune redirection au J2 | La base devient un **argument** : `make_page(const Response&, const Url& base)`, alimenté par `TabState::current_url`. Au J5a, `Response` gagnera `final_url` et l'argument est déjà en place (§5.2) |
| « `DomHost::WriteHook = std::function<html::WriteOutcome(std::string_view)>` existe **exactement parce que** `web/dom` n'a pas le droit de connaître `web/html` » | **Nommer `html::WriteOutcome` EST connaître `web/html`.** L'arête interdite serait créée par la ligne même qui prétend l'éviter, et `couches.py` la rejetterait à la première exécution | `WriteOutcome` descend dans `src/web/dom/write_outcome.hpp`, en-tête **feuille** ; `web/html` l'inclut par l'arête autorisée `html → dom` (§4.2) |

Et **une nuance**, qui n'est pas une erreur mais qui aurait été écrite comme un fait faux : il
a été dit que *« `tools/couches.py` ne connaît pas encore `web/text` »*. **Sa fonction
`couche()` le dérive déjà mécaniquement** (`tools/couches.py:63-78`, `"web/" + parts[1]` pour
tout chemin sous `src/web/`). Ce qui manque, c'est qu'aucune arête de `INTERDIT` ne nomme les
modules neufs — onze à ajouter (§4.3), pas une fonction à corriger.

---

## 20. Ce que ce jalon ne fait pas

Il n'exécute **aucun script**. Il suspend sur `<script>`, il porte le contenu et l'attribut
`src`, il compte, il le dit à l'écran — et il reprend sans rien avoir exécuté. `web/js` et
`web/bind` n'existent pas, et **aucun de leurs types n'est écrit** : les deviner aujourd'hui,
sans appelant pour corriger la devinette, coûterait plus cher que de les écrire au J3.

Il ne lit **aucune feuille de style**. Le contenu de `<style>` est tokenisé en RAWTEXT puis
jeté ; `<link rel=stylesheet>` est un élément comme un autre. Il n'y a **aucune couleur** dans
une page au J2 — le style d'un segment se déduit de son **élément**, jamais d'un style calculé.

Il ne peint **aucune image**. `<img>` entre dans l'arbre et n'occupe pas une cellule.

Il ne parle à **aucun réseau**. `file:` et `data:` seuls, comme au jalon 1.

Il ne construit **pas** l'arbre que la norme décrit : ni les 23 modes d'insertion, ni
l'algorithme d'adoption, ni le foster parenting, ni le contenu étranger — donc pas les trois
états `CdataSection*`, et le tokeniseur est « WHATWG complet **sauf** ces trois-là ». Un `<b>`
mal imbriqué sortira mal imbriqué. C'est la décision 1, et le `TreeBuilder` est écrit pour être
**remplacé** au J5a, pas étendu.

Il ne copie **rien**. `text_in_range()` et `source_at()` reçoivent enfin une implémentation qui
lit la liste d'affichage — elles n'ont toujours **aucun appelant de production**, et la
sélection arrive au J4 au plus tôt.

**Et ce qu'il faut dire à l'ouverture, pas à la clôture** : à la fin du jalon 2, le navigateur
**lit** des pages ; il ne les **peint** toujours pas. Le mode lecture n'est pas un mouchard
jetable — il reste le repli pour `text/plain`, la base de l'arbre d'accessibilité, et le rendu
du jour où la mise en page rendra les armes. Mais une page du web réel ouverte au J2
s'affichera en noir et blanc, sans colonnes et sans images. La première vraie page en couleurs,
c'est le jalon 4, et c'est exactement l'objet du jalon 3 d'y arriver avec chaque couture de
celui-ci **enfin appelée**.
