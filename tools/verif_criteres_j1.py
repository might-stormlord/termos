#!/usr/bin/env python3
"""LES CRITÈRES 3, 4 ET 5 DU §14.5, en une sonde (jalon 1 du Navigateur).

Redimensionner replie le texte autrement · `PgDn` et la molette défilent,
dans le moteur · fermer la fenêtre fait disparaître `--web-renderer` sans
laisser de zombie.

Elle complète `verif_navigateur.py` (les critères 1 et 2, l'ouverture au
clic) et `verif_contrepression.py` (le lien saturé). Écrite à l'origine
comme un script jetable de `/var/tmp` pendant la tâche 12 : VERSIONNÉE
ENSUITE, parce qu'un critère d'acceptation qu'on ne peut plus rejouer n'est
plus une mesure, c'est une affirmation — et ce jalon s'est construit sur la
distinction.

⚠️ JAMAIS DANS LE FLUX BRUT : une trame positionne le curseur puis écrit,
elle n'a pas de retours à la ligne ; chercher un motif dans les octets bruts
ne trouve rien. On rejoue toujours via `sonde.screen()` / `sonde.grid_has()`.

⚠️ AVANT TOUTE CHOSE : le pid du bureau RÉEL, par le LANCEUR installé
(`~/.local/bin/termos --status`), jamais par le binaire nu
(`~/.local/libexec/termos --status` ment : « aucun démon » alors que le
bureau tourne). Revérifié À LA FIN que ce même pid vit encore — quatre
sondes de ce projet ont déjà tué la session de travail de l'utilisateur.

⚠️ DEUX FENÊTRES PARTAGENT LA MÊME DÉCORATION : la première occurrence de
`[×]` dans la grille est celle du Terminal ouvert par défaut, pas celle du
Navigateur. Le critère 5 vise la fenêtre par sa position, pas par le premier
motif trouvé — c'est le piège qui a coûté un faux échec à la tâche 12.
"""
import os
import re
import subprocess
import sys
import time

_RACINE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _RACINE)
import sonde  # noqa: E402

ok_all = True


def check(label, cond, extra=""):
    global ok_all
    print("   %-58s %s%s" % (label, "OK" if cond else "ECHEC",
                             ("  -- " + extra) if extra and not cond else ""), flush=True)
    if not cond:
        ok_all = False
    return cond


def pid_du_bureau_installe():
    lanceur = os.path.expanduser("~/.local/bin/termos")
    if not os.path.exists(lanceur):
        return None
    r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
    m = re.search(r"pid (\d+)", r.stdout)
    return int(m.group(1)) if m else None


def moteur_de(daemon_pid, timeout=5.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        r = subprocess.run(["ps", "--ppid", str(daemon_pid), "-o", "pid,cmd", "--no-headers"],
                           capture_output=True, text=True)
        for ligne in r.stdout.splitlines():
            ligne = ligne.strip()
            if not ligne:
                continue
            morceaux = ligne.split(None, 1)
            if len(morceaux) != 2:
                continue
            pid_s, cmd = morceaux
            if "--web-renderer" in cmd:
                return int(pid_s)
        time.sleep(0.2)
    return None


def etat_process(pid):
    r = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)], capture_output=True, text=True)
    return r.stdout.strip()


avant = pid_du_bureau_installe()
print("== Bureau reel AVANT : pid %s" % avant)

def _ouvrir():
    """Un bureau NEUF, Navigateur ouvert au clic. Rendu a chaque critere."""
    client_pid, fd = sonde.spawn()
    sonde.suivre(fd, 1.0)
    d = sonde.daemon_pid()
    check("demon de la sonde present", d is not None)

    sonde.ouvrir(fd, "navig")
    lignes = sonde.grid_has(fd, "Navigateur", seconds=3.0)[1].split("\n")
    sonde.montre(lignes, "fenetre par defaut (etroite)")

    return client_pid, fd, d

def critere3(fd, _d):
    # ---- Critere 3 : redimensionner replie autrement ----
    print("\n=== CRITERE 3 : redimensionner replie le texte autrement ===")
    vu, avant_txt = sonde.grid_has(fd, "PRETTY_NAME", seconds=3.0)
    lignes_avant = avant_txt.split("\n")
    check("le contenu initial est visible", vu)
    # capture la deuxieme ligne du contenu (juste sous PRETTY_NAME) comme
    # empreinte de la mise en page etroite.
    idx = next((i for i, l in enumerate(lignes_avant) if "PRETTY_NAME" in l), -1)
    ligne_suivante_avant = lignes_avant[idx + 1] if idx >= 0 else ""
    print("   empreinte etroite (ligne sous PRETTY_NAME): %r" % ligne_suivante_avant.rstrip())

    # ⚠️ ON DEFILE AVANT D'ELARGIR, ET CE N'EST PAS UN ORNEMENT (revue
    # finale du jalon 1, I2 de la tranche 5). Sans ce PgDn, la sonde
    # redimensionne depuis LE HAUT du document, ou le defaut reel --
    # st.scroll jamais reborne apres une mise en page qui RACCOURCIT le
    # document -- est structurellement invisible : au sommet, scroll vaut
    # deja 0. Mesure de la revue : 35 rangees a 10 colonnes, scroll a 30,
    # puis 200 colonnes -> 2 rangees, scroll toujours a 30 => ECRAN
    # ENTIEREMENT BLANC. C'est le geste exact du critere 3.
    os.write(fd, b"\x1b[6~")  # PgDn
    time.sleep(0.4)
    lignes_defile = sonde.suivre(fd, 0.8)
    check("PgDn a bien defile avant l'elargissement (le critere mesure quelque chose)",
          not any("PRETTY_NAME" in l for l in lignes_defile))

    # La poignee (glyphe "◢", wm/decor.cpp) DE LA FENETRE NAVIGATEUR -- PAS
    # une position calculee a l'avance : le Terminal ouvert par defaut au
    # demarrage est en cascade juste derriere, DECALE, et sa PROPRE poignee
    # est visible elle aussi. Navigateur a ete ouvert en dernier => sa
    # cascade est la plus decalee vers le bas-droite => sa poignee est celle
    # dont (y, x) est la PLUS GRANDE parmi toutes les occurrences.
    # (Cherchee sur la grille d'AVANT le PgDn : defiler le CONTENU ne
    # deplace ni le cadre ni sa poignee.)
    poignees = [(y, l.find("◢")) for y, l in enumerate(lignes_avant) if "◢" in l]
    py, px = max(poignees) if poignees else (-1, -1)
    check("la poignee de redimensionnement est localisee", py >= 0 and px >= 0)
    print("   poignee trouvee en (x=%d, y=%d) ; glisser vers (+33,+6)" % (px, py))
    sonde.glisser(fd, px, py, px + 33, py + 6)
    time.sleep(0.6)
    vu2, apres_txt = sonde.grid_has(fd, "PRETTY_NAME", seconds=3.0)
    lignes_apres = apres_txt.split("\n")
    sonde.montre(lignes_apres, "apres elargissement (defile)")
    # ⚠️ LA GARDE QUI MANQUAIT (revue finale, I2 de la tranche 5) : `vu2`
    # etait calcule ici et JAMAIS RELU. Si PRETTY_NAME a disparu apres le
    # redimensionnement -- ecran blanc, moteur mort, fenetre detruite --
    # alors idx2 == -1, donc ligne_suivante_apres == "", qui DIFFERE d'un
    # ligne_suivante_avant non vide : le check du repli rapportait OK
    # precisement dans le cas ou le redimensionnement avait detruit le
    # contenu. Meme famille que le defaut n° 9 du dossier (« un predicat
    # tranche sur lignes[:1] ne peut jamais echouer »).
    check("le contenu est toujours visible APRES le redimensionnement", vu2)
    idx2 = next((i for i, l in enumerate(lignes_apres) if "PRETTY_NAME" in l), -1)
    ligne_suivante_apres = lignes_apres[idx2 + 1] if idx2 >= 0 else ""
    print("   empreinte large (ligne sous PRETTY_NAME):  %r" % ligne_suivante_apres.rstrip())
    check("le repli a change (moteur redecoupe selon la largeur reelle)",
         ligne_suivante_avant.rstrip() != ligne_suivante_apres.rstrip())


def critere4(fd, _d):
    # ---- Critere 4 : PgDn et molette defilent, DANS LE MOTEUR ----
    print("\n=== CRITERE 4 : PgDn et molette defilent, dans le moteur ===")
    sonde.grid_has(fd, "PRETTY_NAME", seconds=3.0)
    os.write(fd, b"\x1b[6~")  # PgDn
    time.sleep(0.4)
    lignes1 = sonde.suivre(fd, 0.8)
    sonde.montre(lignes1, "apres PgDn")
    check("PgDn a fait defiler (PRETTY_NAME a quitte le haut du contenu)",
         not any("PRETTY_NAME" in l for l in lignes1))

    # remonte tout en haut, puis un cran de molette (3 rangees, moteur)
    os.write(fd, b"\x1b[5~")  # PgUp, pour revenir en haut
    time.sleep(0.4)
    sonde.suivre(fd, 0.6)
    lignes_top = sonde.grid_has(fd, "PRETTY_NAME", seconds=3.0)[1].split("\n")
    check("PgUp revient bien en haut", any("PRETTY_NAME" in l for l in lignes_top))
    # roue, DANS la zone de contenu (colonne/rangee a l'interieur de la
    # fenetre du navigateur -- {2,1,44,14}, contenu a partir de (3,3))
    os.write(fd, b"\033[<65;20;8M")
    time.sleep(0.4)
    lignes_roue = sonde.suivre(fd, 0.8)
    sonde.montre(lignes_roue, "apres un cran de molette")
    # ⚠️ TOUR DE CORRECTION 1 (revue) : ce predicat portait sur
    # `lignes_roue[:1]` -- la SEULE rangee 0, celle de la barre de titre du
    # Terminal, ou PRETTY_NAME ne peut structurellement JAMAIS apparaitre.
    # Le check passait donc TOUJOURS, meme molette debranchee. Corrige en
    # portant sur la grille ENTIERE, meme forme que la verification PgDn
    # seize lignes plus haut.
    check("la molette a fait defiler aussi (PRETTY_NAME n'est plus tout en haut)",
         not any("PRETTY_NAME" in l for l in lignes_roue))


def critere5(fd, d):
    # ---- Critere 5 : fermer la fenetre tue le moteur, sans zombie ----
    print("\n=== CRITERE 5 : fermer la fenetre => --web-renderer disparait, sans Z ===")
    moteur = moteur_de(d)
    check("le processus --web-renderer existe (ps --ppid demon)", moteur is not None)
    print("   pid moteur : %s" % moteur)

    # sonde.screen() est un rejeu SIMPLE (voir sonde.py) : il ne traite pas
    # les sequences d'effacement (\033[K, \033[2J) -- juste apres un
    # redimensionnement, une simple suivre() peut donc laisser des
    # fragments d'un ancien rendu plus large dans la grille REJOUEE (pas a
    # l'ecran reel). grid_has() force un repeint complet (\x01r) : chaque
    # cellule est explicitement reecrite depuis rien, artefact impossible.
    lignes_menu = sonde.grid_has(fd, "Navigateur", seconds=2.0)[1].split("\n")
    # ⚠️ PAS la premiere occurrence de "[x]" -- la fenetre Terminal (ouverte
    # par defaut au demarrage) porte LA MEME decoration, et Terminal::can_
    # close() demande une confirmation (un shell tourne dedans) alors que
    # WebApp n'en demande aucune (App::can_close() par defaut). Fermer la
    # PREMIERE trouvee fermerait le Terminal, pas le Navigateur -- rencontre
    # pour de vrai au premier essai. On cherche sur la ligne de titre qui
    # porte "Navigateur" precisement.
    y_titre = next((i for i, l in enumerate(lignes_menu) if "Navigateur" in l and "[" in l), -1)
    x, y = (-1, -1)
    if y_titre >= 0:
        col = lignes_menu[y_titre].find("[×]")
        if col < 0:
            col = lignes_menu[y_titre].find("[x]")
        if col >= 0:
            x, y = col, y_titre
    check("le bouton de fermeture [x]/[×] DE NAVIGATEUR est localise", x >= 0 and y >= 0)
    if x >= 0:
        sonde.clic(fd, x, y)
        time.sleep(0.5)
        lignes_final = sonde.suivre(fd, 1.0)
        sonde.montre(lignes_final, "apres clic sur [x]")
        # TOUR DE CORRECTION 1 (revue, M8) : le premier membre de ce OU
        # tranchait la grille jointe a [:2000] -- une constante magique
        # sans effet a 80x24 (la grille jointe fait 1943 caracteres), mais
        # qui tronquerait EN SILENCE a toute geometrie plus grande, rendant
        # ce membre vrai par troncature plutot que par disparition reelle.
        # Le second membre seul est deja le bon test, precis : une ligne de
        # TITRE (« [_] » cote a cote avec « Navigateur ») ne doit plus
        # exister nulle part.
        check("la fenetre Navigateur a disparu",
              not any("Navigateur" in l and "[_]" in l for l in lignes_final))

        # TOUR DE CORRECTION 1 (revue, M9) : SANS CETTE GARDE, un `moteur`
        # a None (le check precedent a deja echoue) ferait `ps -p None`,
        # dont la sortie vide vaut `disparu = True` -- « le processus a
        # disparu » deviendrait vrai pour un processus qui n'a JAMAIS
        # existe. Sans effet sur le code de sortie ici (le check ligne 171
        # a deja bascule ok_all), mais le LOG affirmerait le contraire de
        # la realite.
        if moteur is None:
            check("le processus --web-renderer a disparu", False, "aucun pid a verifier")
            check("jamais zombie", False, "aucun pid a verifier")
            return

        limite = time.time() + 3.0
        disparu = False
        aucun_z = True
        while time.time() < limite:
            st = etat_process(moteur)
            if st == "":
                disparu = True
                break
            if "Z" in st:
                aucun_z = False
                break
            time.sleep(0.2)
        check("le processus --web-renderer a disparu", disparu, "stat=%s" % etat_process(moteur))
        check("jamais zombie", aucun_z, "stat=%s" % etat_process(moteur))


# UN BUREAU NEUF PAR CRITERE, et ce n'est pas de la prudence de principe :
# le critere 3 ELARGIT la fenetre, et une fenetre elargie fait tenir tout
# /etc/os-release d'un coup -- `PgDn` n'a alors plus rien a defiler et le
# critere 4 echoue pour une raison qui n'est pas la sienne. C'est
# exactement ce qui est arrive en versionnant ce fichier : les trois
# sondes jetables de la tache 12 mesuraient chacune sur un bureau neuf, et
# les fondre en une seule boucle a fabrique un faux echec.
for _nom, f in (("3", critere3), ("4", critere4), ("5", critere5)):
    client_pid, fd, d = _ouvrir()
    try:
        f(fd, d)
    finally:
        sonde.close(client_pid, fd)


apres = pid_du_bureau_installe()
print("\n== Bureau reel APRES : pid %s" % apres)
check("bureau reel intact (meme pid)", avant is not None and avant == apres)

print("\n=== %s ===" % ("CRITERES 3/4/5 : TOUS VERIFIES" if ok_all else "AU MOINS UN ECHEC"))
sys.exit(0 if ok_all else 1)
