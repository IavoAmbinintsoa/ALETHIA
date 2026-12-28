# Alethia

**Alethia** est un moteur de recherche hors-ligne en ligne de commande (C++20) pour collections locales de fichiers PDF. Il combine la pertinence lexicale **TF-IDF** (cosinus) et un **PageRank creux personnalisé par la requête** sur un graphe documentaire induit par similarité des $k$ plus proches voisins et citations explicites.

Les formules et algorithmes suivent l’article mathématique de référence [`docs/adr/pagerank_search_engine-2.pdf`](docs/adr/pagerank_search_engine-2.pdf).

---

## Architecture

Le projet est structuré en quatre cibles CMake distinctes :

- `libs/core` (`alethia::core`) : calcul pur sans entrées-sorties (analyseur lexical UTF-8 FR/EN + Snowball, index inversé TF-IDF, BM25, graphe creux CSC $Q$, PageRank personnalisé creux Algorithme 2, fusion des scores, métriques `P@k`, `MAP`, `nDCG@k`). Ne dépend d’aucune autre bibliothèque interne.
- `libs/services` (`alethia::services`) : cas d’usage (`IndexService`, `SearchService`, `EvalService`) et interfaces abstraites (`IPdfExtractor`, `ICatalogRepository`, `IIndexStore`, `ISnapshotManager`).
- `libs/adapters` (`alethia::adapters`) : extraction page par page via `poppler-cpp` (avec repli optionnel vers `ocrmypdf`), catalogue SQLite (`catalog.sqlite`), index binaire versionné lu par `mmap` (`index.bin`) et publication atomique via `.alethia/CURRENT`.
- `apps/alethia` (`alethia`) : exécutable CLI unique (`CLI11`).

---

## Prérequis et installation

### Dépendances

Les dépendances C++ sont gérées par **vcpkg** via [`vcpkg.json`](vcpkg.json) :

- `cli11`
- `sqlite3`
- `poppler` (sans fonctionnalités GUI)
- `libstemmer` (Snowball)
- `gtest`

Outils système requis sous Linux :

- Compilateur C++20 (`g++` ou `clang++`)
- `cmake` (>= 3.20), `ninja-build`, `pkg-config`, `nasm` (pour les dépendances de `poppler`)
- **Optionnel** : `ocrmypdf` (uniquement si vous passez `--ocr` pour les PDF scannés sans texte extractible)

### Bootstrap de vcpkg (si non installé)

```bash
git clone --depth=1 https://github.com/microsoft/vcpkg.git ~/vcpkg
~/vcpkg/bootstrap-vcpkg.sh -disableMetrics
```

### Compilation et tests

```bash
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$HOME/vcpkg/scripts/buildsystems/vcpkg.cmake" \
  -DALETHIA_WARNINGS_AS_ERRORS=ON

cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Le binaire compilé se trouve dans `build/apps/alethia/alethia`.

---

## Utilisation

### Conventions CLI

- **Résultats** sur `stdout` ; **diagnostics, avertissements et erreurs** sur `stderr`.
- **Codes de sortie** :
  - `0` : succès
  - `1` : erreur d’exécution (index absent, fichier illisible, erreur d’E/S)
  - `2` : erreur de syntaxe ou d’arguments CLI
- Option globale `-d, --index-dir` (par défaut `.alethia`) et `--json` pour une sortie structurée JSON.

### 1. Indexer un dossier de PDF (`index`)

```bash
./build/apps/alethia/alethia index ./mes_pdfs
```

Options principales :
- `-k, --neighbors <N>` : nombre de voisins $k$ dans le graphe documentaire (défaut : `10`)
- `--beta <val>` : poids $\beta \ge 0$ des citations explicites par titre exact (défaut : `1.0`)
- `--ocr` : active le repli externe `ocrmypdf` si un PDF ne contient pas de texte extractible
- `-d, --index-dir <chemin>` : dossier d’index cible (défaut : `.alethia`)

Exemple avec paramètres personnalisés :

```bash
./build/apps/alethia/alethia index ./mes_pdfs -k 10 --beta 1.0 -d .alethia
```

### 2. Rechercher dans la collection (`search`)

```bash
./build/apps/alethia/alethia search "pagerank personnalise"
```

Chaque résultat affiche le **titre**, le **score**, la **page la plus pertinente**, le **chemin du fichier** et un **extrait** :

```text
[1] Query-Personalized PageRank for Searching Unlinked Document Collections (score: 0.9612)
    Page:    8
    File:    /chemin/vers/pagerank_search_engine-2.pdf
    Excerpt: ...For the query q = "pagerank", s(q) = (0, 1/sqrt(3), ...)...
```

Options principales :
- `-n, --top-k <N>` : nombre maximal de résultats affichés (défaut : `10`)
- `--alpha <val>` : facteur d’amortissement $\alpha \in [0, 1)$ (défaut : `0.85`)
- `--lambda <val>` : pondération $\lambda \in [0, 1]$ entre TF-IDF et PageRank (défaut : `0.7` ; `1.0` = TF-IDF pur)
- `--eps <val>` : tolérance d’arrêt en norme $\ell^1$ (défaut : `1e-8`)
- `--global-pagerank` : utilise une téléportation uniforme $\mathbf{v} = \mathbf{e}/N$ au lieu de $\mathbf{v}(q)$

### 3. Consulter l’état de l’index (`status`)

```bash
./build/apps/alethia/alethia status
```

Affiche l’instantané actif pointé par `.alethia/CURRENT`, la version du format binaire, le nombre de documents, de pages, la taille du vocabulaire, les arêtes $\mathrm{nnz}(Q)$ et le nombre de nœuds pendants.

### 4. Évaluer et comparer les modèles (`eval`)

```bash
./build/apps/alethia/alethia eval eval/sample_qrels.tsv -k 10
```

Compare **TF-IDF ($\lambda=1$)**, **BM25**, **PageRank global ($\mathbf{v}=\mathbf{e}/N$)** et **Alethia personnalisé** selon `P@k`, `MAP` et `nDCG@k`.

Format du fichier `qrels.tsv` (séparé par des tabulations) :

```tsv
# Q	<query_id>	<requête>
# R	<query_id>	<nom_fichier_ou_titre>	<note_pertinence>
Q	q1	personalized pagerank teleportation
R	q1	pagerank_paper.pdf	2
```

---

## Stockage et publication atomique

Chaque exécution d’`index` écrit un instantané complet dans `.alethia/snapshots/<snapshot_id>/` (`catalog.sqlite` + `index.bin`), synchronise les fichiers sur disque, puis met à jour `.alethia/CURRENT` de façon atomique (`CURRENT.tmp` + `fsync` + `rename`). Les lecteurs (`search`, `status`, `eval`) ouvrent `index.bin` en lecture seule via `mmap`.
