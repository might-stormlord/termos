#!/usr/bin/env python3
"""LA CONTRE-PRESSION, mesurée bout en bout (tâche 12, §14.5 et §7.3 de la
spec navigateur -- "une page qui se repeint sans cesse ; l'OutQueue du
client ne déborde jamais -- ni Clean, ni surtout Dirty").

CE QUE "LE CLIENT" VEUT DIRE ICI : PAS l'OutQueue interne de WebApp (celle
qui parle au MOTEUR, browser.hpp: `out_`) -- celle du DÉMON vers le VRAI
TERMINAL de l'utilisateur (`client->out`, src/daemon/daemon.cpp:55,
plafond `kBackpressureCeiling` = 1 Mio). C'est CETTE file que la contre-
pression du J1 doit protéger : un lien SSH lent, ou -- ici -- un lecteur qui
s'arrête complètement.

LE MÉCANISME QUI FAIT CASCADER LA CONTRE-PRESSION JUSQU'AU DÉMON, EXPLIQUÉ
UNE FOIS : cette sonde arrête de LIRE le PTY. Le tampon noyau du PTY finit
par se remplir ; l'écriture de sortie du CLIENT (`write_all(STDOUT_FILENO,
...)`, src/client/client.cpp) bloque alors à son tour ; le client, à
boucle unique, cesse de lire QUOI QUE CE SOIT -- y compris son propre
socket vers le démon ; le socket du démon vers CE client se remplit à son
tour ; et c'est SEULEMENT LÀ que `client->out` (le plafond mesuré ici) peut
déborder. Chaque maillon de cette chaîne est un tampon noyau ordinaire :
rien n'est instrumenté à la main, c'est le mécanisme RÉEL.

CE QUE CETTE SONDE PEUT PROUVER, ET CE QU'ELLE NE PEUT PAS :
  - Un débordement DIRTY (le pire, "surtout" dans le brief) est OBSERVABLE
    DE L'EXTÉRIEUR : `drop_client(nullptr)` ferme la connexion SANS message
    `Detached` (daemon.cpp le fait exprès -- un flux désynchronisé ne se
    répare pas par un message de plus). Le CLIENT, lisant un EOF nu, imprime
    « le démon a fermé la connexion sans annoncer de détachement » et QUITTE
    (client.cpp). Le processus client qui meurt PENDANT le test EST la
    preuve d'un Dirty -- rien d'autre ne le fait mourir ainsi.
  - Un débordement CLEAN, lui, ne fait RIEN d'observable de l'extérieur --
    `invalidate()` + un repeint complet de plus, en silence, précisément
    parce que c'est le cas RÉCUPÉRABLE. Cette sonde ne peut donc PAS prouver
    l'absence de Clean sans instrumenter le démon lui-même ; elle le dit
    plutôt que de prétendre le contraire. Ce qu'elle prouve à la place est
    l'invariant qui compte vraiment côté utilisateur : la connexion survit,
    et le contenu redevient correct dès que la lecture reprend.

⚠️ TOUR DE CORRECTION 1 (revue, I5) — CE QUE CE SCÉNARIO PRÉCIS NE PEUT PAS
APPROCHER : `daemon.cpp:748-749` ne pousse une trame dans `client->out` que
si `client->differ->frame(...)` rend un ANSI non vide, c'est-à-dire si
QUELQUE CHOSE a changé depuis la dernière composition. Une fois le client
saturé (il ne lit plus RIEN, y compris son propre socket vers le démon),
plus aucun `Resize` ni cran de molette n'atteint le démon -- le seul
`dirty_` restant est le réveil de fond à 1 Hz (horloge, compteurs système),
qui pousse quelques dizaines d'octets par seconde, pas de quoi approcher le
plafond de 1 Mio en 10 s. « Le client survit » est donc vrai dans ce
scénario QUOI QU'IL ARRIVE côté `client->out` -- y compris si `drop_client`
lui-même était cassé pour un VRAI débordement. Cette sonde établit un
invariant plus étroit, mais réel : la chaîne PTY -> client -> socket ->
démon encaisse une saturation complète en ENTRÉE ET EN SORTIE sans jamais
perdre la session, et le contenu redevient correct dès que la lecture
reprend. Elle NE TESTE PAS le plafond de `client->out` lui-même -- ni Clean
ni Dirty n'ont de chemin réel pour survenir ici, et le dire vaut mieux que
de laisser le verdict imprimé suggérer le contraire.

⚠️ AVANT TOUTE CHOSE : le pid du bureau RÉEL de la machine, par le LANCEUR
installé. Vérifié À LA FIN que ce même pid vit encore.
"""
import fcntl
import os
import re
import struct
import subprocess
import sys
import termios
import time

_RACINE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, _RACINE)
import sonde  # noqa: E402

ok_all = True


def check(label, cond, extra=""):
    global ok_all
    print("   %-58s %s%s" % (label, "OK" if cond else "ECHEC",
                             ("  -- " + extra) if extra and not cond else ""),
          flush=True)
    if not cond:
        ok_all = False
    return cond


def encore_vivant(pid):
    """WNOHANG, mais une SEULE récolte : un pid déjà récolté fait lever
    ChildProcessError (ECHILD) au second appel, jamais un (0, 0) silencieux --
    à distinguer de « vivant », pas à laisser remonter."""
    try:
        return os.waitpid(pid, os.WNOHANG) == (0, 0)
    except ChildProcessError:
        return False


def pid_du_bureau_installe():
    lanceur = os.path.expanduser("~/.local/bin/termos")
    if not os.path.exists(lanceur):
        return None
    r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
    m = re.search(r"pid (\d+)", r.stdout)
    return int(m.group(1)) if m else None


def texte_pour_stress(chemin, paragraphes=80, largeur_visee=400):
    """Même générateur déterministe que mesure_bande_passante.py (xorshift64*,
    jamais rand() ni l'horloge) -- un texte plus long ENCORE, pour que
    chaque redimensionnement recompose une page qui pèse vraiment lourd."""
    mots = ("le navigateur tisse une page de texte plein sans images ni "
            "reseau tandis que le moteur replie chaque ligne a la largeur "
            "du viewport fourni par le chrome qui possede la barre et la "
            "ligne d etat seule la zone de contenu traverse le fil sous "
            "forme d une grille complete jamais d un differentiel car le "
            "demon possede deja le seul diffeur du projet et un second "
            "etage serait un etat de plus a garder synchronise de part et "
            "d autre d une frontiere faillible").split()
    etat = [0x9E3779B97F4A7C15]

    def xs():
        x = etat[0]
        x ^= (x << 13) & 0xFFFFFFFFFFFFFFFF
        x ^= (x >> 7)
        x ^= (x << 17) & 0xFFFFFFFFFFFFFFFF
        etat[0] = x & 0xFFFFFFFFFFFFFFFF
        return etat[0]

    lignes = []
    for _ in range(paragraphes):
        ligne = ""
        while len(ligne) < largeur_visee:
            mot = mots[xs() % len(mots)]
            ligne = (ligne + " " + mot) if ligne else mot
        lignes.append(ligne)
    with open(chemin, "w", encoding="ascii") as fh:
        fh.write("\n".join(lignes) + "\n")


def resize_pty(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


def main():
    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    chemin_texte = "/var/tmp/t12_texte_stress.txt"
    texte_pour_stress(chemin_texte)
    print("== Texte de stress ecrit : %s (%d octets)" %
          (chemin_texte, os.path.getsize(chemin_texte)))

    client_pid, fd = sonde.spawn()

    # TOUR DE CORRECTION 1 (revue, I4) : voir verif_navigateur.py pour le
    # diagnostic complet -- un `return 1` depuis L'INTERIEUR du `try`
    # sautait la revarification finale du pid, textuellement APRES le
    # try/finally. Corrige de la meme facon : le corps vit dans une
    # fonction imbriquee, un `return` depuis la ne quitte que `corps()`.
    def corps():
        sonde.suivre(fd, 1.0)
        d = sonde.daemon_pid()
        if not check("le demon de la sonde existe", d is not None):
            return

        print("\n== Ouverture du Navigateur, navigation vers le texte de stress")
        sonde.ouvrir(fd, "navig")
        vu, _ = sonde.grid_has(fd, "Navigateur", seconds=3.0)
        if not check("la fenetre Navigateur est apparue", vu):
            return
        os.write(fd, b"\x0c")
        sonde.suivre(fd, 0.4)
        os.write(fd, ("file://" + chemin_texte).encode())
        sonde.suivre(fd, 0.4)
        os.write(fd, b"\r")
        vu, _ = sonde.grid_has(fd, "navigateur", seconds=5.0)
        if not check("le texte de stress s'affiche avant le debut du test", vu):
            return

        duree = 10.0
        print("\n== %.0f s de pression : redimensionnements rapides ET defilement, "
              "SANS RIEN LIRE" % duree)
        # DEUX SOURCES DE PRESSION À LA FOIS : le redimensionnement force un
        # RELAYOUT COMPLET (donc une trame lourde) à chaque appel ; la roue
        # force un DÉFILEMENT (donc un contenu différent à chaque fois,
        # jamais deux trames identiques que le Differ pourrait annuler).
        # Le détail crucial : cette boucle N'APPELLE JAMAIS os.read(fd).
        # C'est ce silence-là qui remonte la pression jusqu'au démon --
        # voir le docstring en tête de fichier pour la chaîne complète.
        # ⚠️ PIÈGE RENCONTRÉ EN ÉCRIVANT CETTE SONDE, ET CORRIGÉ ICI : des
        # ÉCRITURES BLOQUANTES vers `fd` peuvent DEADLOCKER LE SCRIPT LUI-
        # MÊME. Une fois que le client cesse de lire son stdin (parce que
        # SON écriture vers stdout est déjà bloquée -- voir le docstring),
        # le tampon noyau d'ENTRÉE du PTY finit par se remplir à son tour,
        # et un os.write() bloquant ne rend alors jamais la main : plus rien
        # ne le débloquera jamais, puisque PERSONNE ne lira plus ce PTY tant
        # que CE script est figé dans ce write(). C'est exactement le
        # symptôme mesuré au premier essai (délai global dépassé). O_NONBLOCK
        # transforme ce blocage en un signal utile : « le client est
        # désormais aussi saturé qu'on peut le rendre », qui met fin à la
        # phase de pression au lieu de la bloquer pour de bon.
        fl = fcntl.fcntl(fd, fcntl.F_GETFL)
        fcntl.fcntl(fd, fcntl.F_SETFL, fl | os.O_NONBLOCK)

        tailles = [(24, 80), (55, 140), (30, 100), (48, 160)]
        t0 = time.time()
        n_resize = 0
        n_roue = 0
        sature = False
        while time.time() - t0 < duree:
            rows, cols = tailles[n_resize % len(tailles)]
            resize_pty(fd, rows, cols)   # ioctl, jamais bloquant : sans risque
            n_resize += 1
            try:
                os.write(fd, b"\033[<65;40;10M")   # roue, bas, dans le contenu
                n_roue += 1
            except BlockingIOError:
                sature = True
                break
        print("   %d redimensionnements, %d crans de molette envoyes, en aveugle%s"
              % (n_resize, n_roue,
                 " (sature avant l'echeance -- le client ne lit plus DU TOUT)"
                 if sature else ""))
        if sature:
            # Le reste du délai NE PEUT RIEN AJOUTER (plus personne ne lit
            # l'entrée), mais laisser le tampon noyau reposer, sans le
            # vider, est la pression elle-même -- on la tient jusqu'à
            # l'échéance annoncée plutôt que de l'écourter en silence.
            time.sleep(max(0.0, duree - (time.time() - t0)))
        fcntl.fcntl(fd, fcntl.F_SETFL, fl)   # redevient bloquant pour la suite

        print("\n== Le client a-t-il survecu SANS RIEN LIRE ?")
        vivant_avant_lecture = encore_vivant(client_pid)
        check("le processus client est encore vivant (aucun Dirty ne l'a fait quitter)",
             vivant_avant_lecture)
        if not vivant_avant_lecture:
            print("!! UN DIRTY OVERFLOW A PROBABLEMENT EU LIEU -- drop_client(nullptr) ferme")
            print("   la connexion SANS message Detached, et c'est exactement ce que")
            print("   client.cpp signale par « le demon a ferme la connexion sans")
            print("   annoncer de detachement » avant de quitter.")

        print("\n== On reprend la lecture : combien d'octets s'etaient accumules ?")
        rattrapage, _ = sonde.read_for(fd, 5.0)
        n_drain = len(rattrapage.encode("utf-8", "replace"))
        print("   %d octets draines au rattrapage" % n_drain)
        # TOUR DE CORRECTION 1 (revue, I5) : ce chiffre, honnetement, dit a
        # quel point ce scenario est LOIN du plafond qu'il pretendait garder
        # -- pas une preuve supplementaire, une mesure de la distance.
        plafond = 1024 * 1024
        print("   soit %.1f %% du plafond client->out (%d o, daemon.cpp:35) sur %.0f s de "
              "pression --" % (100.0 * n_drain / plafond, plafond, duree))
        print("   ce scenario NE PEUT PAS l'approcher : voir le docstring en tete de fichier.")

        print("\n== Le bureau redevient-il coherent une fois la lecture reprise ?")
        # Retour à une taille standard pour que sonde.grid_has() (rejoue en
        # 80x24) reste valide -- voir mesure_bande_passante.py pour le piège
        # exact que ça évite.
        resize_pty(fd, 24, 80)
        time.sleep(0.5)
        # ⚠️ PAS "navigateur" ICI : plus de 2000 crans de molette ont été
        # mis en file (chacun défile de 3 rangées, borné par max_scroll) --
        # le défilement clampe presque certainement tout en bas du document,
        # et LEQUEL des ~58 mots du vocabulaire tombe dans les 12 dernières
        # rangées visibles est affaire de hasard, pas de correction. Rencontré
        # pour de vrai en premier jet : la grille était parfaitement correcte
        # (barre d'URL, titre, texte replié et lisible), seul le mot cherché
        # était absent PAR HASARD de cette page-là. On vérifie plutôt l'URL,
        # qui ne dépend d'aucun défilement.
        vu, texte = sonde.grid_has(fd, "t12_texte_stress", seconds=6.0)
        check("la barre d'URL porte toujours la bonne adresse (session coherente)", vu)

        print("\n== Le client est-il TOUJOURS vivant, meme apres tout ce rattrapage ?")
        vivant_final = encore_vivant(client_pid)
        check("le processus client est toujours vivant a la fin", vivant_final)

    try:
        corps()
    finally:
        sonde.close(client_pid, fd)

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    check("le bureau reel de la machine est INTACT (meme pid qu'avant)",
         avant is not None and avant == apres)

    # TOUR DE CORRECTION 1 (revue, I5) : le verdict ne dit plus "CONTRE-
    # PRESSION VERIFIEE" -- cette sonde ne fait JAMAIS approcher le plafond
    # de client->out (voir le docstring), donc ce n'est PAS ce qu'elle a
    # etabli. Ce qu'elle etablit, plus etroit mais reel : la session
    # survit intacte a une saturation complete (entree ET sortie).
    print("\n=== %s ===" % ("SATURATION ENTREE/SORTIE SURVECUE, SESSION INTACTE -- le plafond "
                            "de client->out lui-meme n'est PAS approche ici (voir docstring)"
                            if ok_all else "ECHEC"))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
