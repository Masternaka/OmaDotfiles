# OmaDotfiles — Audit et améliorations

> Analyse statique réalisée le 22 décembre 2026. Aucune modification de code effectuée.
> Le socle est propre : bonne séparation `Theme` / `Translator` / `FilePicker`, tests Qt solides, thème Omarchy bien géré.
> Ce document sert de checklist pour appliquer les améliorations plus tard.

---

## Priorités hautes (bugs / risques)

### 1. Git synchrone sur le thread UI — gel de l'interface

- [ ] **Problème** : `refresh()` lance jusqu'à 3 commandes `git` synchrones (`backend.cpp:380-416`), puis `updateDiffForSelected()` en lance 3 de plus (`backend.cpp:558-602`), chacune avec un timeout de 5 s (`runGitSync`, `backend.cpp:322-336`). Un dépôt lent ou verrouillé peut geler l'interface plusieurs secondes. Le watcher déclenche `refresh()` sans debounce (`backend.cpp:73-77`). Même problème pour `git add -A` dans `commitChanges` (`backend.cpp:1054-1059`).
- [ ] **Correction** : passer les commandes Git en asynchrone ou dans un worker, ajouter un debounce sur les événements du watcher, et ne plus bloquer le thread GUI.

### 2. Rafraîchissement automatique incomplet

- [ ] **Problème** : `rebuildWatcher()` ne surveille que la racine du dépôt, `.git/HEAD` et `.git/index` (`backend.cpp:183-199`). Les modifications dans les sous-dossiers (ex. `.config/hypr/...`), dans `.git/refs/heads/*`, ou dans les fichiers locaux du home ne déclenchent rien. Le watcher est reconstruit à chaque `refresh()`, ce qui peut perdre des événements.
- [ ] **Correction** : surveiller les sous-dossiers utiles et `.git/refs/heads`, ou rafraîchir au regain de focus ; éviter de reconstruire le watcher à chaque rafraîchissement.

### 3. Parsing fragile de `git status`

- [ ] **Problème** : `backend.cpp:401-415` ne gère pas l'échappement des chemins non-ASCII/espaces produits par `--porcelain` (`core.quotePath`), ni les cas renommés proprement.
- [ ] **Correction** : utiliser `git status --porcelain=v1 -z` (et éventuellement `-c core.quotePath=false`) et parser les enregistrements séparés par NUL.

### 4. Échecs silencieux / faux succès

- [ ] `setRepoSettings()` ignore les codes de retour de `git remote add/set-url`, puis affiche « Repository settings updated » (`backend.cpp:1022-1042`).
- [ ] En cas d'échec de `ensureRepoInitialized()`, `m_repoPath` a déjà été muté en mémoire (`backend.cpp:1011-1020`) : valider/initialiser avant de modifier l'état, ou revenir à l'ancienne valeur.
- [ ] Le commentaire « Keep an already-cloned repository's origin remote » contredit la logique `!repoSwitched` qui supprime `origin` (`backend.cpp:1030-1033`). Clarifier l'intention et aligner code + commentaire.
- [ ] Dans le dialogue de settings, `remoteUrlField` est prérempli avec l'ancien remote : changer de dépôt puis valider recopie l'ancienne URL sur le nouveau dépôt (`Main.qml:681-686`). Vider/réinitialiser le champ remote quand le chemin du dépôt change, ou ne l'appliquer que s'il a été modifié.
- [ ] `deployEntries()` ignore silencieusement les échecs de backup/lien et `mkpath` (`backend.cpp:888-900`), puis peut annoncer « already linked » à tort. Collecter et afficher les erreurs par item.
- [ ] Les backups utilisent un timestamp à la seconde (`timestampSuffix`, `backend.cpp:1192-1194`) : collision possible, `rename` échoue alors sans message. Utiliser millisecondes/UUID ou incrémenter jusqu'à un nom libre.

### 5. Flux Git incomplet (push / pull / clone)

- [ ] **Problème** : pas de `GIT_TERMINAL_PROMPT=0` ni de timeout/annulation sur push/pull (`runGitAsync`, `backend.cpp:338-378`) → peut rester bloqué indéfiniment en attente de credentials.
- [ ] **Problème** : sur un dépôt fraîchement `git init` avec URL distante, `git pull --rebase` échoue faute d'upstream/`clone` (`backend.cpp:1082-1095`).
- [ ] **Correction** : définir `GIT_TERMINAL_PROMPT=0` (et gérer askpass/erreur), ajouter un timeout et un bouton d'annulation. Pour un dossier vide avec remote, proposer un clone automatique ou faire `pull origin <branche>` + configurer le tracking. Vérifier aussi `git` au démarrage (`QStandardPaths::findExecutable`) et remonter une erreur claire au lieu de retomber sur `branchName = "main"` (`backend.cpp:391-395`).

### 6. Perte de données possible

- [ ] `replaceLocalWithRepo()` supprime la copie locale sans backup (`backend.cpp:786-788`), alors que le README promet des backups automatiques. Ajouter un backup ou une confirmation explicite.
- [ ] Les dialogues se ferment même quand l'action échoue : `onAccepted` ignore le retour de `addCustomItem` / `commitChanges` (`Main.qml:603,648,686`). Garder le dialogue ouvert et afficher l'erreur inline.
- [ ] `Q` n'est pas désactivé quand `backend.busy` (`Main.qml:68`) : on peut quitter pendant un Git en cours. Ajouter `!backend.busy`.
- [ ] `copyPathRecursive` recopie tel quel un lien symbolique relatif (`backend.cpp:1133-1141`), ce qui casse sa cible dans le dépôt. Résoudre la cible ou préserver la sémantique.
- [ ] Un item dont un parent est déjà un symlink (ex. `.config` tracké) est vu en conflit car `isSymlinkTo` ne résout pas les parents. Gérer ce cas ou interdire le tracking d'un ancêtre déjà lié.

### 7. État incohérent / sémantique des statuts

- [ ] `refresh()` émet `itemsChanged` avant de mettre à jour `selectedIndex` (`backend.cpp:533-540`) : mettre à jour tout l'état avant d'émettre les signaux.
- [ ] Sans dépôt initialisé, l'UI affiche quand même « Working tree clean » (`Main.qml:317-319`) : afficher un état explicite.
- [ ] Un fichier tout juste tracké apparaît « Modified » (car non commité dans Git) : distinguer état du lien et état Git, ou renommer le libellé.

### 8. Portal file picker — course possible

- [ ] La connexion au signal `Response` est faite après réception du chemin de requête (`portalfilepicker.cpp:59-74`), alors que `handle_token` permet de prédire le chemin ; une réponse très rapide peut être perdue.
- [ ] Vérifier que `onPortalResponse(uint,QVariantMap)` correspond bien à la signature D-Bus selon les environnements.

---

## Architecture & performance

- [ ] **Découper `Backend`** (1194 lignes) : config, découverte, statut, copie/suppression de fichiers, Git et état UI sont mélangés. Extraire `GitRunner`, `ConfigStore`, `DotfilesService`.
- [ ] **Typer les items** : remplacer les `QVariantMap` et les statuts en chaînes magiques dupliquées C++/QML par un `Q_GADGET` + `QAbstractListModel` avec rôles et enum de statut.
- [ ] **Diff** : plafonner aussi les diffs normaux (actuellement seulement les conflits à 64 Ko, `backend.cpp:592`), colorer les lignes `+/-`, permettre la sélection du texte, et afficher le contenu des nouveaux fichiers non suivis (actuellement seulement `+ chemin`).
- [ ] **Réduire les appels Git** : combiner `git diff` / `git diff --cached` / `git ls-files` quand c'est possible.
- [ ] **Chemins XDG** : `~/.config/omarchy`, `~/.local/state/omarchy`, `~/.config/omadotfiles` sont en dur ; respecter `XDG_CONFIG_HOME` / `XDG_STATE_HOME` ou `QStandardPaths`.
- [ ] **CMake** : `Qt6::Test` est requis dans `find_package` même pour les builds de production et les tests sont toujours compilés (`CMakeLists.txt:12,28-32`). Rendre les tests optionnels (`include(CTest)`, `BUILD_TESTING`). Remplacer éventuellement le `file(GLOB ...)` par une liste explicite.
- [ ] **Version** : `main.cpp` code `0.1.0` à la main alors que CMake n'a pas de `VERSION`. Définir `project(... VERSION ...)` et passer une définition de compilation.
- [ ] **Scripts** : `bin/build` cache la sortie de configuration et utilise `nproc` (non portable hors Linux/GNU) ; améliorer les messages d'erreur.

---

## UX / i18n / documentation

### Documentation

- [ ] **README désynchronisé du code** : `D` est documenté comme « Deploy all tracked dotfiles » (`README.md:22`) mais appelle `deploySelected()` (`Main.qml:61`, aide QML incluse) ; `deployAll()` est du code mort (`backend.cpp:918`). La fonctionnalité « all tracked dotfiles at once » n'existe pas dans l'UI.
- [ ] La touche `X` n'est pas dans le tableau README.
- [ ] « Replace local » ne fait pas de backup (contrairement à la promesse du README).
- [ ] Ajouter une section prérequis/dépendances (Arch : `base-devel cmake git dbus qt6-base qt6-declarative qt6-svg`), la licence, et comment lancer les tests.

### i18n

- [ ] Les dialogues `OK` / `Cancel` utilisent les boutons standards Qt mais seuls les catalogues JSON maison sont chargés (`main.cpp:33-34`) : les traductions Qt natives (`qtbase_fr.qm` pour OK/Annuler, menus contextuels) ne sont pas chargées. Charger le `.qm` Qt correspondant ou définir des boutons traduits dans `Main.qml`.
- [ ] `resources.qrc` liste manuellement `en/fr/da` (`src/resources.qrc:5-7`) ; le test vérifie les catalogues de `src/i18n` mais pas leur embarquement dans le `.qrc`. Ajouter un test ou une génération pour éviter qu'une nouvelle langue soit oubliée.

### UX

- [ ] Garder les dialogues ouverts en cas d'erreur, avec message inline.
- [ ] Demander confirmation avant les actions destructrices.
- [ ] Afficher un état vide/erreur explicite quand le dépôt n'est pas initialisé.
- [ ] Liste : ajouter recherche/filtrage, regroupement par catégorie (`category` est calculé mais jamais affiché), et éviter que les 16 presets « Missing » encombrent la vue.
- [ ] Vérifier que la sélection clavier garde l'item visible (`ListView` sans `positionViewAtIndex`).
- [ ] Donner des noms accessibles aux boutons icônes `⚙`, `↻`, `×`.
- [ ] **À vérifier sur la version Qt cible** : `Material.roundedScale: theme.radius` (`Main.qml:121` et suivantes) — dans les Qt récents la propriété attend une énumération (`Material.NotRounded/SlightlyRounded/FullyRounded`), pas un rayon en pixels ; avec `radius = 0` les tests ne détectent pas le problème.

---

## Tests / CI

- [ ] Bonne couverture backend/thème/traduction/QML, mais **aucun test** de `commitChanges` / push / pull (on peut tester contre un dépôt bare local), des échecs Git/réseau, du rafraîchissement par watcher, ni du portal D-Bus.
- [ ] Ajouter un `GitRunner` injectable ou un faux `git` pour tester les erreurs et vérifier le non-blocage de l'UI.
- [ ] Le test QML capture les warnings du moteur (`tests/omadotfiles_tests.cpp:596-634`), mais pas de `qmllint` en CI. Ajouter `qmllint`, un test d'installation (`cmake --install --prefix ...`), éventuellement `-Werror` et un job de packaging Arch (aucun PKGBUILD ni workflow de release alors que le commentaire CI mentionne un package Arch, `.github/workflows/test.yml:15`).
- [ ] Le commentaire CI mentionne des tests sur fichiers illisibles/groupes (`test.yml:29-30`) qui n'existent plus dans `tests/omadotfiles_tests.cpp` : mettre à jour le commentaire ou restaurer les tests.

---

## Quick wins (rapport effort / impact)

1. [ ] Debounce + passage en asynchrone de `refresh()` et des commandes Git (plus gros gain ressenti).
2. [ ] Compléter le watcher (sous-dossiers + `.git/refs/heads`, ou rafraîchissement au focus) et parser `git status -z`.
3. [ ] Corriger `setRepoSettings` (codes de retour, rollback de `m_repoPath`, remote non recopié lors d'un changement de dépôt), et rendre les erreurs de `deployEntries` visibles avec backups uniques.
4. [ ] Aligner README / aide QML / raccourcis, ajouter la validation des dialogues et `!backend.busy` sur `Q`.
5. [ ] Rendre `Qt6::Test` optionnel, ajouter `qmllint` + tests Git locaux (bare repo) en CI.
