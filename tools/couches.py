#!/usr/bin/env python3
"""Le garde de la règle de couches de src/web/ (§5 de la spec navigateur).

Frère de tools/balayage.py, et il hérite de sa leçon la plus chère : UN OUTIL
DE VÉRIFICATION QU'ON N'ÉPROUVE PAS DÉRIVE. balayage.py a menti deux fois. Ce
script porte donc `--racine` pour être rejoué contre un arbre dont on connaît
la réponse, et `--essai` qui fabrique une violation en mémoire et vérifie
qu'elle ressort.

CE QU'IL LIT : les `#include "..."` de chaque fichier de src/, rien d'autre.
Il ne compile pas, il ne suit pas les inclusions transitives -- c'est
délibéré : une arête interdite se franchit en ÉCRIVANT un include, et c'est
cette ligne-là qu'on veut voir.

ANGLES MORTS, à connaître avant de le croire :
  - une inclusion TRANSITIVE (a -> b -> c) n'est pas vue ; c'est la règle du
    projet d'inclure ce dont on se sert, pas un trou à boucher ici ;
  - un include écrit en <chevrons> n'est pas vu (le projet n'en écrit pas
    pour ses propres en-têtes) ;
  - un include commenté est vu comme un vrai. Faux positif assumé : il est
    plus sûr de crier sur une ligne morte que de se taire sur une vivante.
"""
import argparse
import io
import os
import re
import sys

INCLUDE_RE = re.compile(r'#include\s*"([^"]+)"')

INTERDIT = {
    ("web/js", "web/dom"),
    ("web/dom", "web/html"),
    ("apps/browser", "web/engine"),
}

# AUCUNE APPLICATION DE CE PROJET N'INCLUT daemon/ -- vérifié le 21 août 2026 :
# apps/ inclut apps, vt, render, common, app, pty et input, et rien d'autre.
#
# ⚠️ CE COMMENTAIRE A DIT LE CONTRAIRE JUSQU'À LA REVUE FINALE DU JALON 1 :
# il annonçait que `src/app/catalog.cpp` résolvait `daemon_exe_path()` pour
# le navigateur, « la seule entorse délibérée à la règle de dépendance ».
# Cette entorse N'EXISTE PLUS : le moteur se lance par l'INODE du démon
# (`engine_exe_path()`, apps/browser/spawn.hpp), pas par le chemin installé,
# et catalog.cpp n'inclut donc plus rien de `daemon/`. Le correctif de fond
# -- un démon qui, après une mise à jour, lançait une AUTRE version comme
# moteur, sur un protocole sans poignée de main de version -- a fait
# disparaître l'exception au passage.
INTERDIT.add(("apps/browser", "daemon"))

# L'INCOHERENCE PLAN/OUTIL TRANCHEE PAR LA TACHE 12 DU JALON 2, ET C'EST LA
# PROSE QUI AVAIT TORT -- pas d'un peu : elle decrivait un etat qui n'a JAMAIS
# existe. Le plan du jalon ecrit « apps/browser -> web/wire SEUL », une regle
# de LISTE BLANCHE ; INTERDIT est une LISTE NOIRE et ne nommait que
# ("apps/browser", "web/engine"), donc l'outil laissait passer web/text,
# web/dom, web/paint, web/loader, web/renderer sans un mot. Et
# `src/apps/browser/browser.cpp:15` inclut `web/url/url.hpp` DEPUIS LE JALON 1
# -- la prose etait donc deja fausse le jour ou elle a ete ecrite, et
# l'appliquer telle quelle aurait casse la branche.
#
# La regle vraie, celle que le code tient : L'APPLICATION NE VOIT QUE LE
# PROTOCOLE ET LES VALEURS, JAMAIS LE MOTEUR. `web/wire` est le protocole
# (browser.hpp:14) ; `web/url` est un type-valeur FEUILLE, qui n'inclut rien de
# web/ et que la barre d'adresse doit pouvoir analyser et reserialiser sans
# demander au moteur. Tout le reste de web/ est le moteur, et il vit dans un
# AUTRE PROCESSUS : une inclusion depuis apps/browser signifierait que le
# bureau embarque une moitie de moteur.
#
# Ecrit en LISTE BLANCHE explicite plutot qu'en ajoutant une paire de plus :
# un module neuf sous web/ (web/js au J3, web/css au J4) doit etre interdit
# PAR DEFAUT a l'application, jamais autorise par oubli.
#
# ATTENTION -- IL A FALLU DEUX ECRITURES POUR QUE CETTE PHRASE SOIT VRAIE. La
# premiere disait « liste blanche » et etait, dans son corps, une ENUMERATION
# FIXE de neuf modules -- c'est-a-dire une liste NOIRE derivee a la main :
#
#     for _m in ("web/text", "web/dom", ..., "web/url"):
#         if _m not in _BROWSER_AUTORISE:
#             INTERDIT.add(("apps/browser", _m))
#
# `web/js`, NOMME DANS LE COMMENTAIRE lui-meme, n'etait pas dans
# l'enumeration : `refus(apps/browser -> web/js)` rendait `[]`, `--strict`
# restait vert, `--essai` restait vert (aucun temoin ne portait web/js), et le
# §12 du dossier de reprise affirmait au relecteur que le cas etait couvert.
# Un ensemble ferme ne peut pas exprimer une regle sur un ensemble OUVERT :
# la moitie « par defaut » est une REGLE, elle vit dans refus().
_BROWSER_AUTORISE = {"web/wire", "web/url"}

# LES ONZE ARETES DU JALON 2 (§4.3 de la spec du jalon). couches.py savait
# DEJA deriver web/text, web/dom, web/html et web/paint -- couche() rend
# "web/" + parts[1] pour n'importe quel chemin sous src/web/, et le dire
# autrement serait faux. Ce qui manquait, c'est qu'AUCUNE arete d'INTERDIT
# ne nommait ces modules : le jeu contenait exactement quatre paires.
INTERDIT |= {
    # web/text est une FEUILLE : elle transforme des octets en UTF-8 et ne
    # connait ni arbre, ni analyseur, ni protocole. Sa position dans l'ordre
    # est la plus basse de tout src/web/.
    ("web/text", "web/dom"), ("web/text", "web/html"), ("web/text", "web/paint"),
    ("web/text", "web/engine"), ("web/text", "web/loader"), ("web/text", "web/wire"),
    ("web/text", "web/url"),
    # L'arbre ne connait ni le peintre, ni le chargeur : la peinture LIT le
    # DOM, le DOM ne sait pas qu'on le peint.
    ("web/dom", "web/paint"), ("web/dom", "web/loader"),
    # Le peintre ne connait pas l'analyseur : il lit un arbre, pas un flux.
    ("web/paint", "web/html"),
    # Et l'analyseur ne connait pas le peintre.
    ("web/html", "web/paint"),
}

# LA FAMILLE QUE LE J1 N'AVAIT PAS BESOIN DE FERMER : aucun module de
# src/web/ autre que web/renderer n'inclut daemon/. C'est ce qui interdit
# MECANIQUEMENT a HtmlPage de journaliser (§7.6). L'exemption nommee
# ("web/renderer", "daemon") -- le Journal du moteur -- reste la seule, et
# elle reste VISIBLE dans la sortie.
for _module in ("web/text", "web/url", "web/dom", "web/html", "web/paint",
                "web/loader", "web/engine", "web/wire"):
    INTERDIT.add((_module, "daemon"))

# EXCEPTIONS NOMMÉES, avec leur raison. Une exception qu'on ne peut pas lire
# devient une règle qu'on ne peut pas défendre.
EXEMPTE = {
    # Le moteur ouvre son propre journal (§7 de la spec). `Journal` est de
    # l'infrastructure qui vit sous daemon/ pour des raisons historiques -- le
    # démon a été le premier à en avoir besoin. Le correctif propre est de le
    # promouvoir dans common/, comme oom.hpp et paths.hpp ; il est DIFFÉRÉ,
    # pas oublié.
    ("web/renderer", "daemon"): "Journal, à promouvoir dans common/ (dette notée)",
}

# LA TABLE D'EN-TETES PAR ARETE -- LA REGLE R-C1 DU §4.2, ET LA SEULE FORME
# SOUS LAQUELLE ELLE EST VERIFIABLE.
#
# web/dom, web/html et web/paint ont le droit de NOMMER web/engine, mais
# seulement par ses deux FEUILLES. interrupt.hpp et halt.hpp n'incluent
# RIEN de web/ ; page.hpp, lui, inclut web/wire/wire.hpp (page.hpp) --
# l'inclure depuis web/dom traînerait LE PROTOCOLE DU FIL DANS L'ARBRE, et
# web/engine (HtmlPage) reviendrait en sens inverse. Le cycle passerait par
# deux aretes parfaitement AUTORISEES, et aucun outil qui compare des
# repertoires ne le verrait.
#
# ⚠️ UNE ARETE ABSENTE DE CETTE TABLE EST LIBRE. La table restreint ce
# qu'elle nomme, jamais le reste : sans cela, chaque include de render/ ou
# de common/ demanderait une entree, et la table deviendrait un inventaire
# que personne ne tiendrait a jour.
#
# web/loader n'a QUE interrupt.hpp : il ne met rien en page, donc il n'a
# rien a arreter a mi-chemin. Precedent deja en place (loader.hpp:9).
EN_TETES = {
    ("web/dom", "web/engine"): {"web/engine/interrupt.hpp", "web/engine/halt.hpp"},
    ("web/html", "web/engine"): {"web/engine/interrupt.hpp", "web/engine/halt.hpp"},
    ("web/paint", "web/engine"): {"web/engine/interrupt.hpp", "web/engine/halt.hpp"},
    ("web/loader", "web/engine"): {"web/engine/interrupt.hpp"},
}

# ⚠️ R-C2 N'ENTRE PAS DANS CET OUTIL. « Aucun type de web/engine n'apparait
# dans une signature de web/dom ni de web/paint » est une regle sur les
# SIGNATURES, pas sur les inclusions : un fichier qui nomme SourcePos sans
# inclure page.hpp ne compilerait pas, donc R-C1 l'attrape par ricochet --
# mais un web/dom qui recevrait un jour page.hpp par une inclusion
# transitive echapperait aux deux. R-C2 reste tenue PAR LA REVUE ET PAR LE
# COMPILATEUR ; ce couches.py ne pretend pas la verifier.


def couche(chemin_relatif):
    """Déduit la couche depuis un chemin relatif à src/ (celui d'un fichier
    OU celui d'un include, les deux ont la même forme). Deux segments pour
    chaque sous-répertoire de web/ (web/js, web/dom, web/html, web/engine,
    web/renderer, web/wire...) et pour apps/browser -- les deux seules
    frontières que ce garde surveille à l'intérieur d'un premier segment
    partagé. Tout le reste de apps/ (editor, files, monitor, le terminal à
    plat) reste une seule couche "apps" : aucune règle ne restreint encore
    leurs échanges mutuels, et c'est cette couche unique que la vérification
    du 21 août 2026 désigne."""
    parts = chemin_relatif.split("/")
    # SATELLITE R1 : web/js/regex est la FEUILLE du satellite RegExp (trois
    # segments). ⚠️ AVANT la règle des deux segments : sinon web/js/regex/x.cpp
    # tombe dans "web/js", et scan() JETTE ses arêtes vers web/js (même couche) --
    # la feuille pourrait inclure la machine sans que rien ne sonne.
    if len(parts) > 2 and parts[0] == "web" and parts[1] == "js" and parts[2] == "regex":
        return "web/js/regex"
    if parts[0] == "web" and len(parts) > 1:
        return "web/" + parts[1]
    if parts[0] == "apps" and len(parts) > 1 and parts[1] == "browser":
        return "apps/browser"
    return parts[0]


def _relatif(inc):
    """Un segment ".." OU "." : « web/js/./regex/regex.hpp » est le même fichier
    que « web/js/regex/regex.hpp », mais couche() y lit la couche "web/js" et
    l'arête était jetée par le filtre de couche identique (revue R1, passe 1)."""
    return ".." in inc.split("/") or "." in inc.split("/")


def scan(racine):
    """Toutes les arêtes (fichier, couche_source, couche_incluse, include)
    que portent les `#include "..."` de src/, source et destination
    différentes.

    ⚠️ LE QUATRIÈME CHAMP EST NEUF (jalon 2, tâche 0), ET IL PORTE R-C1.
    Comparer des RÉPERTOIRES ne peut pas dire « web/dom a le droit d'inclure
    web/engine/interrupt.hpp et web/engine/halt.hpp, et RIEN D'AUTRE de
    web/engine » -- or c'est exactement la règle qui empêche page.hpp, et
    donc web/wire/wire.hpp qu'il inclut (page.hpp), de descendre dans
    l'arbre. Sans l'include, l'outil ne voit qu'une arête autorisée.

    Rend AUSSI le nombre de fichiers réellement lus : sans lui, main() ne
    peut pas distinguer « aucune arête interdite » de « je n'ai rien
    ouvert du tout » (voir sa garde de racine vide)."""
    src = os.path.join(racine, "src")
    aretes = []
    fichiers = 0
    for root, _, fs in os.walk(src):
        for f in sorted(fs):
            if not f.endswith((".cpp", ".hpp")):
                continue
            fichiers += 1
            p = os.path.join(root, f)
            rel = os.path.relpath(p, src).replace(os.sep, "/")
            c_de = couche(rel)
            for ligne in io.open(p, encoding="utf-8"):
                m = INCLUDE_RE.search(ligne)
                if not m:
                    continue
                inc = m.group(1)
                # ⚠️ TROU N° 1 DU §18.3 DE LA SPEC DU J3 : "web/js/../dom/host.hpp"
                # rendait couche() == "web/js" == c_de, et l'arête était JETÉE par
                # le filtre c_de != c_vers AVANT que refus() voie le "..". On
                # garde l'include tel qu'écrit pour refus(), mais un ".." ne
                # passe JAMAIS le filtre de couche identique.
                c_vers = couche(inc)
                if c_de != c_vers or _relatif(inc):
                    aretes.append((rel, c_de, c_vers, inc))
    # ⚠️ TROU N° 2 : tests/ ÉTAIT HORS DE PORTÉE. Seuls les tests/test_web_js*.cpp
    # sont balayés (test_web_bind*.cpp a le droit de tout voir), sous la couche
    # source "tests/web_js", et leur chemin est relatif à la RACINE du dépôt
    # ("tests/..."), pas à src/ : c'est ce que _test_js_interdit() attend.
    tests = os.path.join(racine, "tests")
    if os.path.isdir(tests):
        for f in sorted(os.listdir(tests)):
            if not (f.startswith("test_web_js") and f.endswith(".cpp")):
                continue
            fichiers += 1
            rel = "tests/" + f
            for ligne in io.open(os.path.join(tests, f), encoding="utf-8"):
                m = INCLUDE_RE.search(ligne)
                if not m:
                    continue
                inc = m.group(1)
                aretes.append((rel, "tests/web_js", couche(inc), inc))
    return aretes, fichiers


def _browser_interdit(a, b):
    """VRAI ssi `a -> b` est une arête de l'application vers un module de
    `web/` qui n'est PAS sur la liste blanche.

    ⚠️ C'EST UNE RÈGLE, ET C'EST CE QUI FAIT LA DIFFÉRENCE. Un ensemble de
    paires ne peut nommer que les modules qui EXISTENT le jour où on l'écrit ;
    `web/js` (J3) et `web/css` (J4) sont exactement ce que la liste blanche
    dit couvrir et qu'une énumération ne couvrait pas. Ici, tout module sous
    `web/` absent de `_BROWSER_AUTORISE` est refusé, y compris ceux qui
    n'existent pas encore -- « interdit par défaut », pour de vrai.

    Témoin positif de l'épreuve : `apps/browser -> web/js`, un module qui
    n'existe PAS sur cet arbre."""
    return a == "apps/browser" and b.startswith("web/") and b not in _BROWSER_AUTORISE


# LES RÈGLES DU JALON 3 (§4.1 et §18.2 de la spec du J3). DES RÈGLES, PAS DES
# PAIRES : web/css (J4) et web/http (J5a) sont interdits PAR DÉFAUT, jamais
# autorisés par oubli -- la leçon que _browser_interdit() a coûté deux
# écritures.
_BIND_AUTORISE = {"web/js", "web/dom", "web/engine"}   # web/engine restreint par EN_TETES


def _js_interdit(a, b):
    """web/js n'inclut RIEN de web/ sauf les feuilles de web/engine, et n'est
    inclus QUE par web/bind. La seconde clause porte la MOITIÉ INVERSE
    (web/dom, web/html, web/paint, web/text -> web/js) : aucune paire n'est
    nécessaire."""
    # SATELLITE R1 : web/js a le droit d'inclure sa feuille web/js/regex ; la
    # feuille n'est pas « web/js » pour la seconde clause, elle a sa règle.
    if a == "web/js" and b.startswith("web/") and b not in ("web/engine", "web/js/regex"):
        return True
    # ⚠️ I1 : la couche de tests "tests/web_js" N'EST PAS visée -- elle inclut
    # web/js LÉGITIMEMENT (c'est sa raison d'être) et a sa règle propre.
    return b == "web/js" and a not in ("web/bind", "web/js/regex") and not a.startswith("tests/")


def _regex_interdit(a, b):
    """§25.1 : web/js/regex est une FEUILLE -- de web/, elle ne voit que trois
    en-têtes de web/js et interrupt.hpp (EN_TETES), et de src/ rien du tout ; et seul web/js l'inclut
    (web/bind passe par la façade, les tests aussi : _test_js_interdit)."""
    # ⚠️ PAS DE `b.startswith("web/")` : la contrainte du satellite dit « de src/ »,
    # et la feuille n'inclut rien d'autre (common/, render/, ...) non plus.
    if a == "web/js/regex" and b not in ("web/js", "web/engine"):
        return True
    return b == "web/js/regex" and a != "web/js"


def _bind_interdit(a, b):
    """web/bind n'inclut que web/js, web/dom et les feuilles de web/engine, et
    n'est inclus QUE par web/engine. ⚠️ web/url N'Y EST PAS : il arrive par
    TRANSITIVITÉ (host.hpp -> document.hpp -> url.hpp), ce que -MM mesure et
    que cet outil, qui ne lit que les #include directs, n'a pas à autoriser."""
    if a == "web/bind" and b.startswith("web/") and b not in _BIND_AUTORISE:
        return True
    return b == "web/bind" and a != "web/engine"


# LA FERMETURE DU HORS-web/ VERS web/, EN RÈGLE (§18.2). Mesuré le 6 septembre
# 2026 : ONZE couches de src/ n'avaient aucune règle dans aucun sens (app, apps,
# client, common, input, main.cpp, pty, render, shell, vt, wm). Aucune
# n'inclut web/ aujourd'hui sauf les deux de la liste blanche.
_HORS_WEB_AUTORISE = {("apps/browser", "web/wire"), ("apps/browser", "web/url"),
                      ("main.cpp", "web/renderer")}   # sans elle, --strict ROUGE


def _hors_web_interdit(a, b):
    # ⚠️ LES COUCHES DE TESTS ("tests/web_js") NE SONT PAS VISÉES : elles ont
    # leur propre règle (_test_js_interdit) et incluent web/js LÉGITIMEMENT.
    return ((not a.startswith("web/")) and not a.startswith("tests/") and a != ".."
            and b.startswith("web/") and (a, b) not in _HORS_WEB_AUTORISE)


# LA BOUCLE daemon DEVIENT UNE RÈGLE : tout web/* sauf web/renderer (l'EXEMPTE
# nommée). L'ancienne énumération oubliait web/js et web/bind.
def _daemon_interdit(a, b):
    return a.startswith("web/") and b == "daemon" and a != "web/renderer"


def _test_js_interdit(a, b):
    """§18.3 n° 2 : la thèse « eval("1+2") se teste sans arbre » est un énoncé
    SUR LES TESTS. Un tests/test_web_js*.cpp qui inclurait web/dom pour « juste
    vérifier » ne faisait rien sonner.

    ⚠️ I2 : C'EST UNE RÈGLE, PAS UNE ÉNUMÉRATION. Un test js n'inclut RIEN de
    web/ sauf web/js et web/engine (restreint à interrupt.hpp par EN_TETES) :
    web/css (J4) ou web/http (J5a) sont refusés PAR DÉFAUT, existants ou non."""
    return (a == "tests/web_js" and b.startswith("web/")
            and b not in ("web/js", "web/engine"))


EN_TETES[("web/js", "web/engine")] = {"web/engine/interrupt.hpp"}
EN_TETES[("web/bind", "web/engine")] = {"web/engine/interrupt.hpp"}
EN_TETES[("tests/web_js", "web/engine")] = {"web/engine/interrupt.hpp"}
EN_TETES[("web/js/regex", "web/js")] = {"web/js/bornes.hpp", "web/js/number.hpp", "web/js/casse.hpp"}
EN_TETES[("web/js/regex", "web/engine")] = {"web/engine/interrupt.hpp"}


def refus(aretes):
    """Parmi des arêtes (fichier, de, vers, include), celles qu'aucune
    EXEMPTE nommée ne couvre et qui violent SOIT le jeu de paires INTERDIT,
    SOIT la table d'en-têtes par arête EN_TETES (règle R-C1).

    L'ORDRE DES SIX TESTS EST PORTEUR : une EXEMPTE nommée l'emporte sur
    tout -- c'est ce qui garde ("web/renderer", "daemon") lisible plutôt
    que silencieuse -- puis l'include relatif, la paire, la règle du
    navigateur, les règles du J3 (js, bind, hors-web, daemon, tests), enfin
    l'en-tête. Une arête absente des
    trois est LIBRE : la table ne restreint que ce qu'elle nomme, sinon
    chaque include de render/ ou common/ demanderait une entrée."""
    out = []
    for f, a, b, inc in aretes:
        if (a, b) in EXEMPTE:
            continue
        if _relatif(inc):
            # ⚠️ UN INCLUDE RELATIF EST REFUSÉ SANS EXAMEN, ET C'EST LA SEULE
            # RÉPONSE HONNÊTE : `couche()` déduit la couche du CHEMIN, et
            # "../engine/page.hpp" n'en a pas -- elle rendait `".."`, une
            # couche que ni INTERDIT ni EN_TETES ne nomment, donc une arête
            # LIBRE. Tous les includes de ce dépôt sont écrits relativement à
            # `src/` ; celui qui ne l'est pas est soit une erreur, soit la
            # façon exacte de contourner R-C1 sans que rien ne le dise.
            out.append((f, a, b, inc, "include relatif : couche indeterminable"))
        elif (a, b) in INTERDIT:
            out.append((f, a, b, inc, "arete interdite"))
        elif _browser_interdit(a, b):
            out.append((f, a, b, inc, "arete interdite"))
        elif (_js_interdit(a, b) or _bind_interdit(a, b) or _hors_web_interdit(a, b)
              or _daemon_interdit(a, b) or _test_js_interdit(a, b)
              or _regex_interdit(a, b)):
            out.append((f, a, b, inc, "arete interdite"))
        elif (a, b) in EN_TETES and inc not in EN_TETES[(a, b)]:
            out.append((f, a, b, inc, "en-tete hors table (R-C1)"))
    return out


def exemptees(aretes):
    """Les arêtes qui violeraient INTERDIT si EXEMPTE ne les couvrait pas --
    affichées pour que l'exception reste visible, jamais silencieuse."""
    return [(f, a, b, inc) for f, a, b, inc in aretes if (a, b) in EXEMPTE]


def essai():
    """L'ÉPREUVE : fabrique EN MÉMOIRE des arêtes dont on connaît la réponse,
    sans jamais toucher au disque, et vérifie que refus() rend EXACTEMENT
    celles qu'il doit rendre.

    ⚠️ SON CODE DE SORTIE PORTE SUR LE SCRIPT, PAS SUR L'ARBRE, et il a
    fallu la revue finale du jalon 1 (I1 de la tranche 5) pour que la
    distinction soit lisible par une machine. Cette fonction rendait `1`
    DANS LES DEUX BRANCHES -- épreuve réussie et épreuve cassée -- au motif
    qu'« une violation délibérément fabriquée doit sortir non nul ».
    Convention désormais : 0 = l'épreuve a réussi, non nul = le script est
    cassé. Voir le §9 bis de docs/REPRISE.md, où balayage.py a menti de
    cette façon précise, deux fois.

    ⚠️ ET LES TROIS TÉMOINS NÉGATIFS SONT LA MOITIÉ NEUVE (jalon 2, tâche
    0). La table EN_TETES a un mode d'échec que le jeu de paires n'avait
    pas : REFUSER TROP. Une table vide côté valeurs -- {("web/dom",
    "web/engine"): set()} -- ferait ressortir les deux positifs et
    passerait une épreuve purement positive, tout en interdisant à
    web/dom d'inclure halt.hpp, c'est-à-dire en cassant le jalon entier
    dès sa tâche 2. Les négatifs sont ce qui distingue « la règle est
    écrite » de « la règle est écrite JUSTE »."""
    # ⚠️ CHAQUE POSITIF PORTE LA RAISON QU'ON ATTEND, ET PAS SEULEMENT LE FAIT
    # QU'IL RESSORTE (minor différé de la tâche 0, fermé à la tâche 12).
    # L'épreuve ne comparait que des LONGUEURS : deux positifs attrapés tous
    # les deux par le jeu de paires auraient donné le même `2`, et R-C1
    # n'aurait plus été éprouvée du tout sans qu'une seule ligne ne change de
    # couleur. Un compte n'est pas une raison -- c'est la leçon que ce dépôt a
    # payée trois fois.
    positifs = [
        # L'ancien, conservé : une paire d'INTERDIT.
        ("src/web/js/faux.cpp", "web/js", "web/dom", "web/dom/document.hpp",
         "arete interdite"),
        # LE NEUF, ET C'EST EXACTEMENT R-C1 : page.hpp inclut web/wire/wire.hpp
        # (page.hpp) ; l'inclure depuis web/dom traînerait le protocole du
        # fil dans l'arbre, et web/engine reviendrait en sens inverse.
        ("src/web/dom/faux.cpp", "web/dom", "web/engine", "web/engine/page.hpp",
         "en-tete hors table (R-C1)"),
        # LA LISTE BLANCHE DE apps/browser (tâche 12) : le moteur vit dans un
        # AUTRE processus, l'application n'en inclut aucune moitié.
        ("src/apps/browser/faux.cpp", "apps/browser", "web/paint",
         "web/paint/reading_mode.hpp", "arete interdite"),
        # ⚠️ ET LE TÉMOIN QUI MANQUAIT : `web/js` N'EXISTE PAS SUR CET ARBRE.
        # C'est LUI qui éprouve la moitié « par défaut » de la liste blanche --
        # celle qu'une énumération fixe de modules existants ne pouvait pas
        # tenir, et que le §12 du dossier déclarait pourtant acquise. Sans ce
        # témoin, l'épreuve restait verte pendant que `refus(apps/browser ->
        # web/js)` rendait `[]`.
        ("src/apps/browser/faux.cpp", "apps/browser", "web/js",
         "web/js/interp.hpp", "arete interdite"),
        # LE QUATRIÈME ANGLE MORT DU DOCSTRING, ET IL LAISSAIT PASSER R-C1
        # ELLE-MÊME : un include RELATIF. `couche("../engine/page.hpp")`
        # rendait `".."`, une couche que ni INTERDIT ni EN_TETES ne nomment --
        # donc une arête LIBRE. Mesuré : `#include "../engine/page.hpp"` dans
        # src/web/dom/document.cpp COMPILE et `--strict` reste vert.
        ("src/web/dom/faux.cpp", "web/dom", "..", "../engine/page.hpp",
         "include relatif : couche indeterminable"),
        # LES TÉMOINS DU JALON 3 (tâche 1 de la phase A).
        ("src/web/js/faux.cpp", "web/js", "web/html", "web/html/parser.hpp",
         "arete interdite"),
        ("src/web/js/faux.cpp", "web/js", "web/engine", "web/engine/page.hpp",
         "en-tete hors table (R-C1)"),
        ("src/web/bind/faux.cpp", "web/bind", "web/html", "web/html/parser.hpp",
         "arete interdite"),
        ("src/web/bind/faux.cpp", "web/bind", "web/engine", "web/engine/html_page.hpp",
         "en-tete hors table (R-C1)"),
        ("src/web/paint/faux.cpp", "web/paint", "web/js", "web/js/js.hpp",
         "arete interdite"),
        # web/css N'EXISTE PAS : c'est lui qui éprouve la moitié « par défaut ».
        ("src/web/css/faux.cpp", "web/css", "web/js", "web/js/js.hpp",
         "arete interdite"),
        ("src/web/js/faux.cpp", "web/js", "daemon", "daemon/journal.hpp",
         "arete interdite"),
        ("src/web/bind/faux.cpp", "web/bind", "daemon", "daemon/journal.hpp",
         "arete interdite"),
        ("src/render/faux.cpp", "render", "web/dom", "web/dom/document.hpp",
         "arete interdite"),
        # I2 : un test js n'inclut RIEN de web/ sauf web/js et les feuilles de
        # web/engine -- web/css n'existe pas, c'est le « par défaut ».
        ("tests/test_web_js_x.cpp", "tests/web_js", "web/css", "web/css/css.hpp",
         "arete interdite"),
        ("tests/test_web_js_x.cpp", "tests/web_js", "web/engine", "web/engine/page.hpp",
         "en-tete hors table (R-C1)"),
        # SATELLITE R1 : web/js/regex est une FEUILLE (§25.1). Elle n'inclut, de
        # web/js, que bornes.hpp, number.hpp et casse.hpp -- jamais la machine.
        ("src/web/js/regex/faux.cpp", "web/js/regex", "web/js", "web/js/vm.hpp",
         "en-tete hors table (R-C1)"),
        ("src/web/js/regex/faux.cpp", "web/js/regex", "web/dom", "web/dom/document.hpp",
         "arete interdite"),
        # ... et elle n'est incluse QUE par web/js (le pont passe par web/js/js.hpp).
        ("src/web/bind/faux.cpp", "web/bind", "web/js/regex", "web/js/regex/regex.hpp",
         "arete interdite"),
        # Revue R1, passe 1 : la clause ENTRANTE de _regex_interdit doit avoir un
        # positif que _bind_interdit n'attrape pas (web/dom -> la feuille).
        ("src/web/dom/faux.cpp", "web/dom", "web/js/regex", "web/js/regex/regex.hpp",
         "arete interdite"),
        # ... l'entree EN_TETES de web/engine (page.hpp est hors table)...
        ("src/web/js/regex/faux.cpp", "web/js/regex", "web/engine", "web/engine/page.hpp",
         "en-tete hors table (R-C1)"),
        # ... la feuille ne voit rien de src/ hors de web/ ("de src/", pas "de web/")...
        ("src/web/js/regex/faux.cpp", "web/js/regex", "common", "common/overloaded.hpp",
         "arete interdite"),
        # ... et l'orthographe "." est refusee comme "..".
        ("src/web/js/faux.cpp", "web/js", "web/js", "web/js/./regex/regex.hpp",
         "include relatif : couche indeterminable"),
    ]
    negatifs = [
        # LES DEUX FEUILLES DE web/engine, nommables depuis l'arbre.
        ("src/web/dom/vrai.cpp", "web/dom", "web/engine", "web/engine/interrupt.hpp"),
        ("src/web/dom/vrai.cpp", "web/dom", "web/engine", "web/engine/halt.hpp"),
        # LA SEULE ARÊTE SORTANTE DE web/dom : Document::base_url() rend un Url&.
        ("src/web/dom/vrai.cpp", "web/dom", "web/url", "web/url/url.hpp"),
        # LES DEUX ARÊTES QUE L'APPLICATION A LE DROIT D'AVOIR, et elles sont
        # RÉELLES : browser.hpp:14 et browser.cpp:15. Sans ces deux témoins,
        # la liste blanche ci-dessus pourrait se refermer sur elle-même et
        # casser la branche sans qu'aucune épreuve ne le dise.
        ("src/apps/browser/vrai.hpp", "apps/browser", "web/wire", "web/wire/wire.hpp"),
        ("src/apps/browser/vrai.cpp", "apps/browser", "web/url", "web/url/url.hpp"),
        # LES NÉGATIFS DU JALON 3 : la règle écrite JUSTE, pas seulement écrite.
        ("src/web/js/vrai.cpp", "web/js", "web/engine", "web/engine/interrupt.hpp"),
        ("src/web/bind/vrai.cpp", "web/bind", "web/js", "web/js/js.hpp"),
        ("src/web/bind/vrai.cpp", "web/bind", "web/dom", "web/dom/host.hpp"),
        ("src/web/engine/vrai.cpp", "web/engine", "web/bind", "web/bind/bind.hpp"),
        ("src/web/js/vrai.cpp", "web/js", "common", "common/overloaded.hpp"),
        ("src/main.cpp", "main.cpp", "web/renderer", "web/renderer/renderer.hpp"),
        # I1 et I2 : la couche de tests a le droit de voir web/js et la feuille.
        ("tests/test_web_js_x.cpp", "tests/web_js", "web/js", "web/js/js.hpp"),
        ("tests/test_web_js_x.cpp", "tests/web_js", "web/engine",
         "web/engine/interrupt.hpp"),
        # SATELLITE R1 : la feuille a le droit de ses trois en-tetes et d'interrupt.hpp,
        # et web/js a le droit d'inclure sa feuille.
        ("src/web/js/regex/vrai.cpp", "web/js/regex", "web/js", "web/js/casse.hpp"),
        ("src/web/js/regex/vrai.cpp", "web/js/regex", "web/js", "web/js/bornes.hpp"),
        ("src/web/js/regex/vrai.cpp", "web/js/regex", "web/engine", "web/engine/interrupt.hpp"),
        ("src/web/js/vrai.cpp", "web/js", "web/js/regex", "web/js/regex/regex.hpp"),
    ]
    v = refus([(f, a, b, inc) for f, a, b, inc, _ in positifs])
    if len(v) != len(positifs):
        print("ECHEC DE L'EPREUVE : %d violation(s) sur %d ressortent" % (len(v), len(positifs)))
        return 1
    # ET LA RAISON, PAS SEULEMENT LE COMPTE.
    for (_f, _a, _b, _i, attendue), (f, a, b, inc, obtenue) in zip(positifs, v):
        if obtenue != attendue:
            print("ECHEC DE L'EPREUVE : %s (%s -> %s) via %s ressort pour la MAUVAISE "
                  "raison -- attendu \"%s\", obtenu \"%s\"" % (f, a, b, inc, attendue, obtenue))
            return 1
    faux = refus(negatifs)
    if faux:
        for f, a, b, inc, _p in faux:
            print("ECHEC DE L'EPREUVE : %s (%s -> %s) via %s refusee A TORT" % (f, a, b, inc))
        return 1
    for f, a, b, inc, pourquoi in v:
        print("ESSAI (arete fabriquee) : %s (%s -> %s) via %s -- trouvee, %s"
              % (f, a, b, inc, pourquoi))
    print("ESSAI (temoins negatifs) : %d arete(s) legitime(s) laissee(s) passer" % len(negatifs))
    print("=== l'epreuve reussit : l'arete interdite ressort ===")
    return essai_disque()


def essai_disque():
    """L'ÉPREUVE QUI TRAVERSE scan(). essai() fabrique des tuples et appelle
    refus() directement : il est AVEUGLE aux deux trous qui vivent DANS scan()
    (le ".." avalé par le filtre de couche, et tests/ hors de portée). C'est la
    critique C1 de la revue du 6 septembre 2026 : le témoin ".." était vert
    AVANT et APRÈS le correctif qu'il devait prouver."""
    import tempfile
    racine = tempfile.mkdtemp(dir="/var/tmp", prefix="couches-essai-")
    try:
        os.makedirs(os.path.join(racine, "src/web/js"))
        os.makedirs(os.path.join(racine, "src/web/js/regex"))
        os.makedirs(os.path.join(racine, "tests"))
        with open(os.path.join(racine, "src/web/js/faux.cpp"), "w") as f:
            f.write('#include "web/js/../dom/host.hpp"\n')
        # SATELLITE R1 : le temoin qui traverse scan(), seul capable de prouver
        # le correctif de couche() (un tuple en memoire porte deja sa couche).
        with open(os.path.join(racine, "src/web/js/regex/faux.cpp"), "w") as f:
            f.write('#include "web/js/heap.hpp"\n')
        with open(os.path.join(racine, "src/web/js/regex/faux_common.cpp"), "w") as f:
            f.write('#include "common/overloaded.hpp"\n')
        with open(os.path.join(racine, "src/web/js/faux_point.cpp"), "w") as f:
            f.write('#include "web/js/./regex/regex.hpp"\n')
        with open(os.path.join(racine, "tests/test_web_js_faux.cpp"), "w") as f:
            f.write('#include "web/dom/document.hpp"\n')
        aretes, _n = scan(racine)
        v = refus(aretes)
        # ⚠️ scan() rend les chemins de src/ RELATIFS À src/ ("web/js/faux.cpp",
        # le format historique de la sortie --strict) et ceux de tests/
        # relatifs à la RACINE. Le brief écrivait "src/web/js/faux.cpp" : faux.
        attendus = {"web/js/faux.cpp", "tests/test_web_js_faux.cpp", "web/js/regex/faux.cpp",
                   "web/js/regex/faux_common.cpp", "web/js/faux_point.cpp"}
        trouves = {f for f, *_r in v}
        if trouves != attendus:
            print("ECHEC DE L'EPREUVE SUR DISQUE : attendu %s, obtenu %s"
                  % (sorted(attendus), sorted(trouves)))
            return 1
        print("ESSAI (sur disque, via scan) : les %d aretes ressortent" % len(attendus))
        return 0
    finally:
        import shutil
        shutil.rmtree(racine, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--racine", default=".", help="racine du depot a balayer")
    ap.add_argument("--strict", action="store_true",
                    help="sort 1 si une arete interdite non exemptee existe")
    ap.add_argument("--essai", action="store_true",
                    help="fabrique une violation en memoire et verifie qu'elle ressort")
    a = ap.parse_args()

    if a.essai:
        return essai()

    aretes, fichiers = scan(a.racine)
    # ⚠️ UNE RACINE SANS LE MOINDRE FICHIER SOURCE N'EST PAS UN ARBRE PROPRE
    # (revue finale du jalon 1, C1 de la tranche 5). `os.walk()` ne rend
    # rien pour un chemin absent : une racine mal orthographiée, un
    # `git archive` oublié, un montage manquant -- tout cela rendait
    # « 0 arete(s) interdite(s) » ET rc=0, c'est-à-dire la forme exacte du
    # verdict vert sans avoir rien mesuré que ce projet traque. Le bilan du
    # jalon invoquait justement ce mode-là pour son voisin balayage.py.
    if fichiers == 0:
        print("RACINE VIDE : aucun fichier source sous %s -- rien n'a ete balaye"
              % os.path.join(a.racine, "src"))
        return 2
    v = refus(aretes)
    for f, c1, c2, inc, pourquoi in v:
        print("INTERDIT : %s (%s -> %s) via %s -- %s" % (f, c1, c2, inc, pourquoi))
    for f, c1, c2, inc in exemptees(aretes):
        print("EXEMPTE  : %s (%s -> %s) via %s -- %s" % (f, c1, c2, inc, EXEMPTE[(c1, c2)]))
    print("=== %d arete(s) interdite(s) ===" % len(v))
    if a.strict and v:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
