#!/usr/bin/env python3
"""Le moteur bloque, mesure bout en bout (tache 11, §7.3.3 de la spec).

Scenario : un moteur VIVANT mais qui n'accepte plus rien -- SIGSTOP l'arrete
completement, exactement comme un moteur fige dans un appel bloquant
(getaddrinfo, p. ex. -- le moteur A LE DROIT de bloquer, decision 3.3). On
envoie un geste (une frappe) qu'il ne pourra jamais echoer, on attend le
seuil de dix secondes, et on verifie TROIS choses : la bande [Attendre]
[Arreter] apparait, la cadence du bureau NE BOUGE PAS pendant l'attente
(mesuree par jiffies() -- c'est le piege que le critere 6 du §14.5 guette),
et [Arreter] est le SEUL chemin qui tue -- jamais un reveil.

⚠️ SIGSTOP EST ASYNCHRONE : ecrire tout de suite apres kill(SIGSTOP) rend un
test discriminant une fois sur deux (lecon du projet). On POLLE la colonne
STAT de `ps` jusqu'a voir 'T' avant d'envoyer le moindre geste -- sans quoi
un geste pourrait encore etre traite par un moteur qui n'a pas fini de
s'arreter, et le test deviendrait un moteur PLEINEMENT VIVANT, pas un
moteur bloque.

⚠️ AVANT TOUTE CHOSE : le pid du bureau REEL de la machine, par le LANCEUR
installe (~/.local/bin/termos --status), jamais par le binaire nu
(~/.local/libexec/termos --status ment). Verifie A LA FIN que ce meme pid
vit encore -- meme discipline que tools/verif_moteur_meurt.py, et pour la
meme raison : quatre sondes de ce projet ont deja tue la session de travail
de l'utilisateur.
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
    """Le pid du processus moteur (--web-renderer), enfant DIRECT du demon
    de LA SONDE -- ps --ppid, jamais une recherche par nom."""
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
    """La colonne STAT de ps pour ce pid, ou '' s'il n'existe plus."""
    r = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)],
                       capture_output=True, text=True)
    return r.stdout.strip()


def attend_arret(pid, timeout=3.0):
    """SIGSTOP EST ASYNCHRONE : on ne procede qu'une fois 'T' (ou 't') vu
    dans la colonne STAT -- jamais tout de suite apres le kill()."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = etat_process(pid)
        if "T" in st:
            return True
        time.sleep(0.05)
    return False


def main():
    avant = pid_du_bureau_installe()
    print("== Bureau reel de la machine, AVANT la sonde : pid %s" % avant)

    client_pid, fd = sonde.spawn()
    moteur = None
    try:
        sonde.suivre(fd, 1.0)
        sonde.ouvrir(fd, "navig")
        lignes = sonde.suivre(fd, 1.5)
        sonde.montre(lignes, "apres ouverture du navigateur")

        d = sonde.daemon_pid()
        if not check("le demon de la sonde existe", d is not None):
            return 1

        print("\n== 1. Le moteur existe (ps --ppid %d)" % d)
        moteur = moteur_de(d)
        if not check("le processus --web-renderer est trouve", moteur is not None,
                     "aucun enfant --web-renderer sous le demon de la sonde"):
            return 1
        print("   pid du moteur : %d" % moteur)

        print("\n== 2. La cadence du bureau AU REPOS (avant tout blocage)")
        avant_repos_j = sonde.jiffies(d)
        time.sleep(2.5)
        repos_delta = sonde.jiffies(d) - avant_repos_j
        check("jiffies raisonnables sur ~2.5 s de repos (delta=%d)" % repos_delta,
             0 <= repos_delta < 50)

        print("\n== 3. SIGSTOP le moteur (simule un blocage -- getaddrinfo, p. ex.)")
        os.kill(moteur, 19)   # SIGSTOP
        arrete = attend_arret(moteur)
        # SIGSTOP EST ASYNCHRONE (lecon du projet) : on l'attend explicitement
        # au lieu de supposer qu'il a deja pris effet.
        if not check("le moteur est bien arrete (STAT porte 'T')", arrete,
                     "stat=%s -- SIGSTOP est asynchrone, jamais suppose instantane" %
                     etat_process(moteur)):
            return 1

        print("\n== 4. Un geste part vers le moteur fige (jamais echo)")
        # Une frappe ordinaire, pas un raccourci du chrome : elle incremente
        # in_seq_ et part en KeyIn -- le moteur, fige, ne pourra jamais
        # l'echoer dans un Status.
        os.write(fd, b"x")
        sonde.suivre(fd, 0.5)

        print("\n== 5. La bande [Attendre] [Arreter] apparait vers dix secondes")
        vu, texte = sonde.grid_has(fd, "Attendre", seconds=13.0)
        lignes_bande = texte.split("\n") if isinstance(texte, str) else []
        sonde.montre(lignes_bande, "grille apres le seuil de blocage")
        check("la bande d'attente porte [Attendre] ET [Arreter]",
             vu and "Arreter" in texte)

        print("\n== 6. La cadence du bureau NE BOUGE PAS pendant l'attente")
        # LE PIEGE DE LA TACHE : une bande codee avec une minuterie neuve
        # ferait tourner le bureau ENTIER a un reveil periodique pour
        # toujours (Session::refresh_delay_ms() prend le MINIMUM sur toutes
        # les fenetres). Meme ordre de grandeur qu'au repos, mesure ci-dessus.
        avant_attente_j = sonde.jiffies(d)
        time.sleep(2.5)
        attente_delta = sonde.jiffies(d) - avant_attente_j
        check("jiffies raisonnables PENDANT l'attente (delta=%d, repos=%d)" %
             (attente_delta, repos_delta),
             0 <= attente_delta < 50)

        print("\n== 7. Le moteur fige est TOUJOURS LA -- rien ne l'a tue tout seul")
        check("le moteur bloque n'a pas ete tue automatiquement",
             etat_process(moteur) != "")

        print("\n== 8. Le clic sur [Arreter] tue le moteur bloque -- le SEUL chemin")
        x, y = sonde.trouve(lignes_bande, "Arreter")
        clic_ok = x >= 0 and y >= 0
        check("le bouton [Arreter] est localise a l'ecran", clic_ok)
        if clic_ok:
            sonde.clic(fd, x, y)
            # SIGKILL AGIT MEME SUR UN PROCESSUS ARRETE (T) : c'est l'une des
            # deux exceptions POSIX (avec SIGCONT) -- inutile de reveiller le
            # moteur avant de le tuer.
            limite = time.time() + 3.0
            tue = False
            while time.time() < limite:
                if etat_process(moteur) == "":
                    tue = True
                    break
                time.sleep(0.1)
            check("le moteur fige est bien mort apres le clic", tue,
                 "stat=%s" % etat_process(moteur))

        print("\n== 9. La bande MORTE (avec [Recharger]) a remplace la bande d'attente")
        vu_mort, texte_mort = sonde.grid_has(fd, "Recharger", seconds=4.0)
        check("[Recharger] apparait, [Attendre] a disparu",
             vu_mort and "Attendre" not in texte_mort)

        print("\n== 10. Aucun zombie")
        limite = time.time() + 3.0
        aucun_z = True
        while time.time() < limite:
            st = etat_process(moteur)
            if st == "":
                break
            if "Z" in st:
                aucun_z = False
                break
            time.sleep(0.2)
        check("le moteur tue n'est jamais reste zombie", aucun_z,
             "stat=%s" % etat_process(moteur))

    finally:
        sonde.close(client_pid, fd)

    apres = pid_du_bureau_installe()
    print("\n== Bureau reel de la machine, APRES la sonde : pid %s" % apres)
    check("le bureau reel de la machine est INTACT (meme pid qu'avant)",
         avant is not None and avant == apres)

    print("\n=== %s ===" % ("MOTEUR BLOQUE VERIFIE" if ok_all else "ECHEC"))
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
