#!/usr/bin/env python3
"""La preuve d'herméticité de web/js et web/bind, PAR LE COMPILATEUR (§4.7 de
la spec du J3). g++ -MM rend la clôture TRANSITIVE exacte, immune à
l'orthographe, aux gabarits et aux modules que le J4 ajoutera.

Elle était écrite en une ligne de shell, et cette ligne avait trois défauts
mesurés par la revue du 6 septembre 2026 : VERTE sans rien mesurer (aucune
garde de code de retour ni de non-vacuité), ROUGE sur du code juste (url.hpp
arrive par document.hpp), et AVEUGLE au ".." (grep -v 'src/web/js/' avalait
src/web/js/../dom/host.hpp). Cet outil ferme les trois.

Codes de sortie : 0 = hermétique ; 1 = une arête ; 2 = RIEN N'A ÉTÉ MESURÉ.
Un 2 n'est JAMAIS un succès."""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile

# CE QUE LA CLÔTURE TRANSITIVE D'UN MODULE A LE DROIT DE CONTENIR SOUS src/web/.
# LISTE D'INCLUSION ANCRÉE, jamais une exclusion : une exclusion se relâche
# jusqu'à ce que la commande passe, une inclusion ne se relâche pas.
AUTORISE = {
    "web/js": [r"^src/web/js/", r"^src/web/engine/interrupt\.hpp$"],
    # SATELLITE R1 : la FEUILLE. Une liste d'inclusion ancrée, fichier par fichier.
    "web/js/regex": [r"^src/web/js/regex/", r"^src/web/js/bornes\.hpp$", r"^src/web/js/number\.hpp$",
                     r"^src/web/js/casse\.hpp$", r"^src/web/js/case_table\.hpp$",
                     r"^src/web/engine/interrupt\.hpp$"],
    # url.hpp : il arrive par document.hpp, que host.hpp inclut ; web/url est
    # une feuille de type-valeur. web/bind N'A PAS le droit de l'inclure
    # DIRECTEMENT (couches.py) -- la division du travail, pas une contradiction.
    "web/bind": [r"^src/web/js/", r"^src/web/bind/", r"^src/web/dom/",
                 r"^src/web/url/url\.hpp$", r"^src/web/engine/interrupt\.hpp$"],
}


def sous_modules_non_declares(racine):
    """⚠️ verifier() globe src/<module>/*.cpp NON récursivement : un .cpp d'un
    sous-répertoire n'était mesuré par RIEN (satellite R1). Tout sous-répertoire
    de web/js ou web/bind qui porte un .cpp doit être un module de AUTORISE."""
    out = []
    src = os.path.join(racine, "src")
    for m in ("web/js", "web/bind"):
        # os.walk : TOUTE la profondeur (src/web/js/regex/sub/w.cpp, passe 1).
        for d, _sous, fs in sorted(os.walk(os.path.join(src, m))):
            rel = os.path.relpath(d, src).replace(os.sep, "/")
            if any(f.endswith(".cpp") for f in fs) and rel not in AUTORISE:
                out.append(rel)
    return out


def deps(racine, cpp):
    r = subprocess.run(["g++", "-std=c++20", "-I", os.path.join(racine, "src"), "-MM", cpp],
                       capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr
    mots = r.stdout.replace("\\\n", " ").split()[1:]   # le premier est la cible "x.o:"
    out = []
    for m in mots:
        # ⚠️ g++ -MM ÉCRIT LE ".." TEL QUEL (mesuré : /…/src/web/js/../dom/host.hpp).
        # Sans normalisation, la liste d'inclusion ancrée ^src/web/js/ l'avalerait,
        # exactement comme l'ancien grep -v. normpath est EXPLICITE même si
        # relpath normalise aussi : la garde ne doit pas dépendre d'un effet de bord.
        rel = os.path.relpath(os.path.normpath(os.path.join(racine, m) if not os.path.isabs(m) else m),
                              racine)
        out.append(rel.replace(os.sep, "/"))
    return out, ""


def verifier(racine, module):
    # ⚠️ I3 : g++ rend des chemins relatifs au CWD ; joints une seconde fois à une
    # racine relative, ils doublaient le préfixe, ne commençaient plus par
    # src/web/ et étaient écartés EN SILENCE (rc=0 sans rien mesurer).
    racine = os.path.abspath(racine)
    cpps = sorted(glob.glob(os.path.join(racine, "src", module, "*.cpp")))
    if not cpps:
        print("RIEN A MESURER : aucun .cpp sous src/%s" % module)
        return 2
    total, fautes = 0, []
    # « mesuré » = dépendances effectivement résolues SOUS src/ (le .cpp lui-même
    # en fait partie : un compte brut n'était jamais nul, la garde était morte).
    mesure = 0
    for cpp in cpps:
        d, err = deps(racine, cpp)
        if d is None:
            print("G++ A ECHOUE sur %s -- rien n'est mesure :\n%s" % (cpp, err))
            return 2
        total += len(d)
        for chemin in d:
            if chemin.startswith("src/"):
                mesure += 1
            # ⚠️ web/js/regex : « de src/ » (contrainte du satellite), pas « de
            # src/web/ » -- la feuille n'atteint rien de common/, render/, ...
            if not chemin.startswith("src/" if module == "web/js/regex" else "src/web/"):
                continue
            if not any(re.search(p, chemin) for p in AUTORISE[module]):
                fautes.append((os.path.relpath(cpp, racine), chemin))
    if mesure == 0:
        print("RIEN A MESURER : aucune dependance resolue sous src/ pour %s" % module)
        return 2
    for cpp, chemin in fautes:
        print("INTERDIT : %s atteint %s (cloture transitive)" % (cpp, chemin))
    print("=== %s : %d dependance(s), %d interdite(s) ===" % (module, total, len(fautes)))
    return 1 if fautes else 0


def essai():
    """L'ÉPREUVE : un arbre-témoin dans /var/tmp dont on connaît la réponse.
    web/js a un .cpp qui passe par ".." (doit ressortir) et un autre qui ne
    prend que la feuille autorisée ; web/bind n'a AUCUN .cpp (doit rendre 2).
    Code de sortie : 0 = l'épreuve a réussi, non nul = l'outil est cassé."""
    racine = tempfile.mkdtemp(dir="/var/tmp", prefix="hermeticite-essai-")
    try:
        for d in ("src/web/dom", "src/web/js", "src/web/js/regex", "src/web/bind", "src/web/engine"):
            os.makedirs(os.path.join(racine, d))
        os.makedirs(os.path.join(racine, "src/common"))
        open(os.path.join(racine, "src/common/x.hpp"), "w").close()
        for h in ("web/dom/host.hpp", "web/engine/interrupt.hpp", "web/js/heap.hpp", "web/js/casse.hpp"):
            open(os.path.join(racine, "src", h), "w").close()
        with open(os.path.join(racine, "src/web/js/a.cpp"), "w") as f:
            f.write('#include "web/js/../dom/host.hpp"\n')
        with open(os.path.join(racine, "src/web/js/b.cpp"), "w") as f:
            f.write('#include "web/engine/interrupt.hpp"\n')
        # SATELLITE R1 : la feuille. c.cpp atteint la machine (doit ressortir),
        # d.cpp ne prend que casse.hpp (doit passer).
        with open(os.path.join(racine, "src/web/js/regex/c.cpp"), "w") as f:
            f.write('#include "web/js/heap.hpp"\n')
        with open(os.path.join(racine, "src/web/js/regex/d.cpp"), "w") as f:
            f.write('#include "web/js/casse.hpp"\n')
        with open(os.path.join(racine, "src/web/js/regex/f.cpp"), "w") as f:
            f.write('#include "common/x.hpp"\n')
        import io
        import contextlib
        sortie = io.StringIO()
        with contextlib.redirect_stdout(sortie):
            rc_js = verifier(racine, "web/js")
            rc_bind = verifier(racine, "web/bind")
            rc_rx = verifier(racine, "web/js/regex")
        texte = sortie.getvalue()
        ok = True
        if rc_rx != 1:
            print("ECHEC DE L'EPREUVE : web/js/regex rend %d, attendu 1" % rc_rx)
            ok = False
        if "c.cpp atteint" not in texte:
            print("ECHEC DE L'EPREUVE : c.cpp (web/js/heap.hpp) n'est PAS ressorti")
            ok = False
        if "f.cpp atteint" not in texte:
            print("ECHEC DE L'EPREUVE : f.cpp (common/x.hpp, hors web/) n'est PAS ressorti")
            ok = False
        if "d.cpp atteint" in texte:
            print("ECHEC DE L'EPREUVE : d.cpp (casse.hpp seul) refuse A TORT")
            ok = False
        if rc_js != 1:
            print("ECHEC DE L'EPREUVE : web/js rend %d, attendu 1" % rc_js)
            ok = False
        if "src/web/dom/host.hpp" not in texte:
            print("ECHEC DE L'EPREUVE : le '..' (web/js/../dom/host.hpp) n'est PAS ressorti")
            ok = False
        if "b.cpp atteint" in texte:
            print("ECHEC DE L'EPREUVE : b.cpp (interrupt.hpp seul) refuse A TORT")
            ok = False
        # I3 : la MÊME racine, passée en chemin RELATIF au cwd. g++ rend des
        # chemins relatifs au cwd ; joints une seconde fois à racine, ils ne
        # commençaient plus par src/web/ et l'outil sortait 0 sans rien mesurer.
        # On se place dans le PARENT : la racine devient un simple nom ("x"), le
        # cas du « --racine sub ». (Un relpath "../../var/tmp/x" masquait le
        # défaut : les ".." se compensaient par hasard.)
        relative = os.path.basename(racine)
        cwd = os.getcwd()
        os.chdir(os.path.dirname(racine))
        try:
            with contextlib.redirect_stdout(io.StringIO()):
                rc_rel = verifier(relative, "web/js")
        finally:
            os.chdir(cwd)
        if rc_rel != 1:
            print("ECHEC DE L'EPREUVE : racine RELATIVE (%s) rend %d, attendu 1 -- "
                  "l'outil sort vert sans rien mesurer" % (relative, rc_rel))
            ok = False
        if rc_bind != 2:
            print("ECHEC DE L'EPREUVE : web/bind sans .cpp rend %d, attendu 2" % rc_bind)
            ok = False
        # SATELLITE R1 : la garde des sous-repertoires. Un src/web/js/autre/e.cpp,
        # sans module dans AUTORISE, doit faire rendre main() non nul en le nommant.
        os.makedirs(os.path.join(racine, "src/web/js/autre"))
        with open(os.path.join(racine, "src/web/js/autre/e.cpp"), "w") as f:
            f.write("")
        os.makedirs(os.path.join(racine, "src/web/js/regex/sub"))
        with open(os.path.join(racine, "src/web/js/regex/sub/w.cpp"), "w") as f:
            f.write("")
        sortie2 = io.StringIO()
        with contextlib.redirect_stdout(sortie2):
            rc_main = main(["--racine", racine])
        if rc_main == 0 or "src/web/js/autre" not in sortie2.getvalue():
            print("ECHEC DE L'EPREUVE : un sous-repertoire non declare (web/js/autre) ne fait pas "
                  "rendre main() non nul en le nommant (rc=%d)" % rc_main)
            ok = False
        if "src/web/js/regex/sub" not in sortie2.getvalue():
            print("ECHEC DE L'EPREUVE : src/web/js/regex/sub/w.cpp (2 niveaux) n'est pas nomme")
            ok = False
        if not ok:
            print(texte)
            return 1
        print("ESSAI : le '..' ressort, interrupt.hpp passe, web/bind sans .cpp rend 2")
        return 0
    finally:
        shutil.rmtree(racine, ignore_errors=True)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--racine", default=".", help="racine du depot")
    ap.add_argument("--module", choices=sorted(AUTORISE), help="un seul module")
    ap.add_argument("--essai", action="store_true", help="l'epreuve sur un arbre-temoin")
    a = ap.parse_args(argv)
    if a.essai:
        return essai()
    orphelins = sous_modules_non_declares(a.racine)
    for o in orphelins:
        print("NON MESURE : src/%s porte des .cpp sans module dans AUTORISE" % o)
    if orphelins:
        return 1
    modules = [a.module] if a.module else [
        m for m in sorted(AUTORISE)
        if glob.glob(os.path.join(a.racine, "src", m, "*.cpp"))]
    if not modules:
        print("RIEN A MESURER : ni src/web/js ni src/web/bind n'ont de .cpp")
        return 2
    codes = [verifier(a.racine, m) for m in modules]
    # Une arête (1) l'emporte sur « rien mesuré » (2), qui l'emporte sur 0.
    return 1 if 1 in codes else 2 if 2 in codes else 0


if __name__ == "__main__":
    sys.exit(main())
