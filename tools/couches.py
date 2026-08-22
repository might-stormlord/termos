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
    if parts[0] == "web" and len(parts) > 1:
        return "web/" + parts[1]
    if parts[0] == "apps" and len(parts) > 1 and parts[1] == "browser":
        return "apps/browser"
    return parts[0]


def scan(racine):
    """Toutes les arêtes (fichier, couche_source, couche_incluse) que
    portent les `#include "..."` de src/, source et destination différentes
    -- un fichier qui s'inclut lui-même n'est jamais une arête entre
    couches.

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
                c_vers = couche(m.group(1))
                if c_de != c_vers:
                    aretes.append((rel, c_de, c_vers))
    return aretes, fichiers


def refus(aretes):
    """Parmi des arêtes (fichier, de, vers), celles qui violent INTERDIT et
    qu'aucune EXEMPTE nommée ne couvre."""
    return [(f, a, b) for f, a, b in aretes
            if (a, b) in INTERDIT and (a, b) not in EXEMPTE]


def exemptees(aretes):
    """Les arêtes qui violeraient INTERDIT si EXEMPTE ne les couvrait pas --
    affichées pour que l'exception reste visible, jamais silencieuse."""
    return [(f, a, b) for f, a, b in aretes if (a, b) in EXEMPTE]


def essai():
    """L'ÉPREUVE : fabrique EN MÉMOIRE une arête qu'on sait interdite, sans
    jamais toucher au disque, et vérifie que refus() la nomme.

    ⚠️ SON CODE DE SORTIE PORTE SUR LE SCRIPT, PAS SUR L'ARBRE, et il a
    fallu la revue finale du jalon 1 (I1 de la tranche 5) pour que la
    distinction soit lisible par une machine. Cette fonction rendait `1`
    DANS LES DEUX BRANCHES -- épreuve réussie et épreuve cassée -- au motif
    qu'« une violation délibérément fabriquée doit sortir non nul ».
    Démontré en cassant `refus()` : rc identique dans les deux cas. Or
    docs/REPRISE-NAVIGATEUR.md documentait le critère de passage comme
    « NON NUL » : toute CI, et tout lecteur, lisait donc une auto-épreuve
    CASSÉE comme une auto-épreuve RÉUSSIE. C'est le seul contrôle qui
    certifie le vérificateur, et sa moitié lisible par une machine ne
    discriminait rien.

    Convention désormais, et c'est la seule qui ne se retourne pas contre
    elle-même : 0 = l'épreuve a réussi (le script voit ce qu'il doit voir),
    non nul = le script est cassé. Voir l'avertissement en tête de fichier
    et le §9 bis de docs/REPRISE.md, où balayage.py a menti de cette façon
    précise, deux fois."""
    fausse = [("src/web/js/faux.cpp", "web/js", "web/dom")]
    v = refus(fausse)
    if not v:
        print("ECHEC DE L'EPREUVE : --essai n'a rien trouve, le script est casse")
        return 1
    for f, a, b in v:
        print("ESSAI (arete fabriquee) : %s (%s -> %s) -- trouvee" % (f, a, b))
    print("=== l'epreuve reussit : l'arete interdite ressort ===")
    return 0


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
    for f, c1, c2 in v:
        print("INTERDIT : %s (%s -> %s)" % (f, c1, c2))
    for f, c1, c2 in exemptees(aretes):
        print("EXEMPTE  : %s (%s -> %s) -- %s" % (f, c1, c2, EXEMPTE[(c1, c2)]))
    print("=== %d arete(s) interdite(s) ===" % len(v))
    if a.strict and v:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
