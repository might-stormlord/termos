#!/usr/bin/env python3
"""LE HARNAIS DE CAMPAGNE DE MUTATION de ssh_os 2.0.

Une mutation remplace une ligne du code de production par une variante
FAUSSE, recompile, relance la suite filtree, restaure, recommence. Une
mutation « morte » est une mutation qu'un test a mordue ; une
« survivante » est presque toujours UN TROU DE TEST, pas une equivalence --
2 sur 246 seulement l'etaient au jalon 3.

Usage :
    cp tools/mutation.py /var/tmp/ma_campagne.py  # puis remplir FILES et M
    DRY=1 python3 /var/tmp/ma_campagne.py      # verifie que chaque motif
                                               # existe EXACTEMENT une fois
    python3 -u /var/tmp/ma_campagne.py > camp.log  # jamais derriere un tube
    python3 -u /var/tmp/ma_campagne.py M4 M7   # rejoue une selection

SIX REGLES, toutes payees comptant :

0. LANCER DEPUIS LA RACINE DU DEPOT, TOUJOURS : `ROOT = os.getcwd()`, donc
   `cd <depot> && python3 -u /var/tmp/ma_campagne.py`. Lance ailleurs, le
   script echoue BRUYAMMENT (FileNotFoundError sur la sauvegarde ou sur le
   restore), jamais en silence -- mais autant ne pas le decouvrir ainsi.
1. COMMITER AVANT. La sauvegarde n'est fiable que sur un arbre propre.
2. SAUVEGARDE FRAICHE ET COMPLETE : `rm -rf <bak>` avant toute campagne
   qui suit une modification. Une sauvegarde de la campagne d'avant
   restaure du code perime et rend des verdicts inattribuables.
   ⚠️ ET LA GARDE CI-DESSOUS NE L'IMPOSE PAS TOUTE SEULE : elle teste
   `os.path.isdir(BAK)`, donc un repertoire EXISTANT MAIS VIDE la desarme
   en silence et le premier restore() leve FileNotFoundError. Constate a la
   revue finale du jalon 1 (M4 de la tranche 5). Faire le `rm -rf`.
3. RESTAURER PAR copyfile + utime, JAMAIS copy2. `copy2` preserve la
   mtime, `make` ne recompile pas, et le binaire teste RESTE MUTE.
   Symptome a connaitre : `[100%] Built target` sans ligne de compilation.
4. NE RIEN LIRE DANS src/ PENDANT LA CAMPAGNE : le fichier y est faux.
   Lire `<bak>/`. Apres tout arret anormal : `diff -q <bak>/<f> src/<f>`
   AVANT de croire quoi que ce soit.
5. VERIFIER LE FILTRE. Une campagne dont FILTERS ne couvre pas les cas qui
   mordent rend « 8 survivantes » qui n'en sont pas. Arrive le 14 aout 2026
   avec un filtre ["files_"] qui ne voyait pas les cas "copy_".

Et : une mutation qui NE COMPILE PAS n'est pas une survivante. `-Werror`
refuse une variable devenue inutilisee ; c'est une mutation INVALIDE, a
compter comme telle. « Toutes les mutations ne compilent pas » veut dire
que c'est la BASE qui ne compile pas.

Enfin : tuer les campagnes orphelines apres tout redemarrage. Un travail de
fond survit a une coupure et continue de muter src/ sous les doigts.
    pgrep -af mutation
"""
import io, os, shutil, subprocess, sys
# ⚠️ LA RACINE SE DEDUIT DU REPERTOIRE COURANT, PAS DU FICHIER. La notice
# ci-dessus montre `cp tools/mutation.py /var/tmp/ma_campagne.py` -- elle
# n'ordonnait PAS de lancer depuis la racine du depot, et ce paragraphe le lui
# faisait dire (petite version du motif « citation inventee » du §10, dans
# l'outil dont le §10 raconte l'histoire) ; la regle 6 de la notice le dit
# desormais pour de vrai. Un calcul par
# __file__ (dirname(dirname(...))) fonctionne tant que le fichier reste sous
# tools/, mais une fois COPIE a plat dans /var/tmp, dirname(dirname(...))
# rend /var au lieu de la racine du depot -- et chaque chemin relatif
# (FILES, BAK, cwd du build) part alors chercher CMakeLists.txt sous /var.
# Jamais un chemin en dur (le depot est public, personne d'autre n'a
# /home/storm) : os.getcwd() est le seul invariant qui tient a la fois pour
# `python3 tools/mutation.py` et pour la copie recommandee.
ROOT = os.getcwd()
# ⚠️ /var/tmp, JAMAIS /tmp (contraintes globales §4, et l'incident du tmpfs
# de 2,7 Go qu'une compilation d'essai a rempli). Ce chemin disait /tmp
# jusqu'a la revue finale du jalon 1 (M4 de la tranche 5) -- dans l'outil
# meme qui enonce ses cinq regles.
BAK = "/var/tmp/sshos-mutation-bak"
# Les fichiers mutes. METTRE LES .hpp AUSSI s'ils sont touches.
FILES = ["src/apps/files/files.cpp"]
# Les prefixes de TEST( a relancer. Trop etroit = fausses survivantes.
FILTERS = ["files_"]
if not os.path.isdir(BAK):
    os.makedirs(BAK)
    for f in FILES:
        shutil.copyfile(os.path.join(ROOT, f), os.path.join(BAK, f.replace("/", "_")))
    print("sauvegarde fraiche creee dans", BAK)
def restore():
    for f in FILES:
        dst = os.path.join(ROOT, f)
        shutil.copyfile(os.path.join(BAK, f.replace("/", "_")), dst)
        os.utime(dst, None)

S = "src/daemon/session.cpp"
D = "src/daemon/daemon.cpp"
P = "src/pty/pty.cpp"
S = "src/daemon/session.cpp"
A = "src/shell/snapassist.cpp"
F = "src/apps/files/files.cpp"
C = "src/apps/files/copy.cpp"
F = "src/apps/files/files.cpp"

# (nom, fichier, motif EXACT a remplacer, remplacement)
# Le motif doit exister exactement une fois : DRY=1 le verifie.
M = [
 ("M1 exemple : une garde retiree", F,
  "  if (pane().visible.empty()) return false;\n", ""),
]

only = sys.argv[1:]
if only: M = [m for m in M if m[0].split()[0] in only]
if os.environ.get("DRY"):
    bad = 0
    for name, rel, old, new in M:
        s = io.open(os.path.join(ROOT, rel), encoding="utf-8").read()
        n = s.count(old)
        if n != 1:
            bad += 1; print("!! %-50s MOTIF (%d)" % (name, n))
    print("=== %d a corriger sur %d ===" % (bad, len(M))); sys.exit(0)
survivors, broken = [], []
for name, rel, old, new in M:
    restore()
    full = os.path.join(ROOT, rel)
    s = io.open(full, encoding="utf-8").read()
    if s.count(old) != 1:
        broken.append((name, "motif")); print("!! %-50s MOTIF (%d)" % (name, s.count(old)), flush=True); continue
    io.open(full, "w", encoding="utf-8").write(s.replace(old, new))
    b = subprocess.run(["cmake", "--build", "build-release", "-j%d" % os.cpu_count()],
                       cwd=ROOT, capture_output=True, text=True, errors="replace")
    # ⚠️ LE CODE DE RETOUR, ET PAS SEULEMENT LA SOUS-CHAINE " error". Il etait
    # ignore : une compilation qui echoue SANS produire " error" (echec
    # d'edition de liens, `make: *** ... Error 1` avec un E majuscule et sans
    # espace devant, disque plein, cmake absent) laissait le BINAIRE PRECEDENT
    # en place, la suite tournait dessus, et la mutation etait rapportee
    # « VIT ». Constate en vrai par la revue finale de la tranche 6 : une
    # mutation qui declenchait -Werror=unused-variable a fait rendre rc=2 a
    # cmake, et le verdict rendu etait celui des mutants PRECEDENTS.
    if b.returncode != 0 or " error" in b.stdout + b.stderr:
        broken.append((name, "ne compile pas")); print("!! %-50s NE COMPILE PAS (rc=%d)" % (name, b.returncode), flush=True); continue
    dead, line = False, ""
    for f in FILTERS:
        try:
            r = subprocess.run(["./build-release/termos_tests", f], cwd=ROOT,
                               capture_output=True, text=True, timeout=300, errors="replace")
            t = [l for l in r.stdout.splitlines() if "en echec" in l]
            cur = t[-1] if t else "PAS DE BILAN"
            if ("0 en echec" not in cur) or r.returncode != 0:
                dead, line = True, "%s: %s" % (f, cur); break
        except subprocess.TimeoutExpired:
            dead, line = True, "%s: DELAI DEPASSE" % f; break
    print("%-4s %-50s %s" % ("mort" if dead else "VIT", name, line), flush=True)
    if not dead: survivors.append(name)
restore()
subprocess.run(["cmake", "--build", "build-release", "-j%d" % os.cpu_count()], cwd=ROOT, capture_output=True)
print("\n=== %d survivants, %d cassees ===" % (len(survivors), len(broken)))
for s_ in survivors: print("  VIT :", s_)
for n, w in broken: print("  CASSEE :", n, "--", w)
