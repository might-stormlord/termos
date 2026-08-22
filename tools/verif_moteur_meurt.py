#!/usr/bin/env python3
"""La mort du moteur, mesurée bout en bout (tâche 5, §7 de la spec).

Scénario : un moteur tué à la main (kill -9) ne doit coûter ni le bureau, ni
un zombie, ni un écran blanc, ni une boucle active. C'est le seul des trois
chemins de mort (crash/OOM, félon, blocage) qu'on peut déclencher sans
corrompre volontairement le protocole -- kill -9 EST la simulation d'un
OOM-kill (§7 : le moteur tourne à oom_score_adj = +500, c'est lui qui doit
tomber en premier quand la mémoire manque).

⚠️ AVANT TOUTE CHOSE : le pid du bureau RÉEL de la machine, par le LANCEUR
installé (~/.local/bin/termos --status), jamais par le binaire nu
(~/.local/libexec/termos --status ment : « aucun démon » même quand le
bureau tourne, voir docs/REPRISE.md §2 bis). Vérifié À LA FIN que ce même
pid vit encore. tools/sonde.py isole déjà ses propres démons par
TERMOS_BOOT_ID (jamais « --daemon dans cmdline + uid », qui trouverait le
bureau vivant), mais quatre sondes de ce projet ont déjà tué la session de
travail de l'utilisateur -- la seule parade qui ne dépend de rien d'autre
est de mesurer le même pid avant et après.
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
                             ("  -- " + extra) if extra and not cond else ""),
          flush=True)
    if not cond:
        ok_all = False
    return cond


def pid_du_bureau_installe():
    """Le pid du VRAI bureau de la machine, par le LANCEUR -- jamais par le
    binaire nu, qui ment (« aucun demon » alors que le bureau tourne)."""
    lanceur = os.path.expanduser("~/.local/bin/termos")
    if not os.path.exists(lanceur):
        return None
    r = subprocess.run([lanceur, "--status"], capture_output=True, text=True, timeout=10)
    m = re.search(r"pid (\d+)", r.stdout)
    return int(m.group(1)) if m else None


def moteur_de(daemon_pid, timeout=5.0):
    """Le pid du processus moteur (--web-renderer), enfant DIRECT du démon
    de LA SONDE -- ps --ppid, jamais une recherche par nom qui pourrait
    trouver n'importe quel autre processus du système."""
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
    """La colonne STAT de ps pour ce pid, ou '' s'il n'existe plus (récolté)."""
    r = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)],
                       capture_output=True, text=True)
    return r.stdout.strip()


def main():
    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    client_pid, fd = sonde.spawn()
    try:
        sonde.suivre(fd, 1.0)

        d = sonde.daemon_pid()
        if not check("le demon de la sonde existe", d is not None):
            return 1

        # ---- LA REFERENCE, MESUREE SUR CE BUREAU-CI, AVANT LE NAVIGATEUR ----
        # ⚠️ C'EST LE CORRECTIF DE CETTE SONDE (revue finale du jalon 1,
        # F-R2). L'etape 7 ne jugeait que sur un SEUIL ABSOLU (« 0 <= delta
        # < 50 jiffies »), jamais contre une reference : elle a declare le
        # critere 6 PASS alors que le demon composait le bureau ENTIER
        # trente fois par seconde apres la mort du moteur -- 29 jiffies,
        # sous le seuil, mais 1,6x un bureau nu. Une sonde qui ne peut pas
        # voir le defaut qu'elle couvre est pire qu'aucune sonde.
        #
        # Les REVEILS discriminent la ou les jiffies ne discriminent pas :
        # 1/s pour un bureau nu contre 30/s pour le defaut, un rapport de
        # 30x contre 1,6x.
        print("\n== 0. Reference : ce bureau AU REPOS, sans navigateur")
        ref_j0, ref_r0 = sonde.jiffies(d), sonde.reveils(d)
        time.sleep(2.5)
        ref_jiffies = sonde.jiffies(d) - ref_j0
        ref_reveils = sonde.reveils(d) - ref_r0
        print("   bureau nu : %d jiffies, %d reveils / 2.5 s" % (ref_jiffies, ref_reveils))
        check("la reference est mesurable (le demon vit et ne ment pas)",
              ref_jiffies >= 0 and ref_reveils >= 0)

        sonde.ouvrir(fd, "navig")
        lignes = sonde.suivre(fd, 1.5)
        sonde.montre(lignes, "apres ouverture du navigateur")

        print("\n== 1. Le moteur existe (ps --ppid %d)" % d)
        moteur = moteur_de(d)
        if not check("le processus --web-renderer est trouve", moteur is not None,
                     "aucun enfant --web-renderer sous le demon de la sonde"):
            return 1
        print("   pid du moteur : %d" % moteur)

        print("\n== 2. kill -9 le moteur (simule un OOM-kill)")
        os.kill(moteur, 9)
        time.sleep(1.0)   # le temps que signalfd -> reap_children -> on_child_exit tournent

        print("\n== 3. La fenetre survit")
        vivant = os.waitpid(client_pid, os.WNOHANG) == (0, 0)
        check("le client (la fenetre) n'a pas quitte", vivant)
        octets, _ = sonde.read_for(fd, 1.0)
        check("le demon envoie encore des trames", len(octets) > 0)

        print("\n== 4. La bande porte le bon texte")
        trouve_msg, texte = sonde.grid_has(fd, "arrete", seconds=4.0)
        lignes_bande = texte.split("\n") if isinstance(texte, str) else []
        sonde.montre(lignes_bande, "grille apres la mort du moteur")
        ok_bouton = "Recharger" in texte
        check("le message ('...arrete') et [Recharger] apparaissent",
             trouve_msg and ok_bouton)

        print("\n== 5. Le bureau repond encore (le clic sur [Recharger] marche)")
        x, y = sonde.trouve(lignes_bande, "Recharger")
        clic_ok = x >= 0 and y >= 0
        check("le bouton [Recharger] est localise a l'ecran", clic_ok)
        if clic_ok:
            sonde.clic(fd, x, y)
            time.sleep(0.5)
            moteur2 = moteur_de(d, timeout=3.0)
            check("un second moteur est bien relance apres le clic",
                 moteur2 is not None and moteur2 != moteur,
                 "aucun nouveau --web-renderer, ou meme pid qu'avant")

        print("\n== 6. Aucun zombie")
        limite = time.time() + 3.0
        aucun_z = True
        while time.time() < limite:
            st = etat_process(moteur)
            if st == "":
                break   # deja recolte : c'est le cas normal
            if "Z" in st:
                aucun_z = False
                break
            time.sleep(0.2)
        check("le moteur tue n'est jamais reste zombie", aucun_z,
             "stat=%s" % etat_process(moteur))

        print("\n== 7. Le demon ne tourne pas a vide")
        # ⚠️ MESURE AVEC UN MOTEUR NEUF ET VIVANT (l'etape 5 vient de le
        # relancer), et c'est la forme la plus severe du critere 6 : le
        # defaut du C1 faisait tourner le bureau ENTIER a 30 Hz DANS LES
        # DEUX ETATS -- moteur mort comme moteur vivant -- tant qu'une
        # fenetre navigateur restait peinte.
        # LE REPOS SE MESURE SUR LA MEME DUREE QUE LA REFERENCE, et il se
        # JUGE contre elle -- jamais contre un seuil absolu (voir l'etape 0).
        repos_j0, repos_r0 = sonde.jiffies(d), sonde.reveils(d)
        time.sleep(2.5)
        delta = sonde.jiffies(d) - repos_j0
        delta_r = sonde.reveils(d) - repos_r0
        print("   navigateur ouvert, au repos : %d jiffies, %d reveils / 2.5 s"
              % (delta, delta_r))
        print("   reference (bureau nu)   : %d jiffies, %d reveils / 2.5 s"
              % (ref_jiffies, ref_reveils))
        # LA MARGE EST LARGE ET LA MESURE RESTE DISCRIMINANTE : le defaut
        # multipliait les reveils par ~30, pas par 3. Le +8 absorbe le bruit
        # d'un bureau qui rafraichit deja son fond d'ecran une fois par
        # seconde et le clic de l'etape 5 qui vient de relancer un moteur.
        check("reveils du meme ordre que le bureau nu (%d contre %d)"
              % (delta_r, ref_reveils),
              0 <= delta_r <= ref_reveils * 3 + 8)
        check("jiffies du meme ordre que le bureau nu (%d contre %d)"
              % (delta, ref_jiffies),
              0 <= delta <= ref_jiffies * 3 + 10)

    finally:
        sonde.close(client_pid, fd)

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    check("le bureau reel de la machine est INTACT (meme pid qu'avant)",
         avant is not None and avant == apres)

    print("\n=== %s ===" % ("MORT DU MOTEUR VERIFIEE" if ok_all else "ECHEC"))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
