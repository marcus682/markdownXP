# markdownXP

A small Markdown viewer for Windows XP and later, written in C89 in a single file. A terminal mode is available on Linux, macOS and BSD.

[English](#english) | [Français](#français)

## English

> Status: experimental. The Windows interface has not been fully tested yet.

### Features

- GitHub-like rendering: headings, lists, quotes, code blocks, tables
- Links between Markdown files and to headings, with back navigation
- Copy button on code blocks
- Local PNG, JPEG, GIF, BMP and TIFF images
- Export to HTML and PDF (A4)
- Font selection (right-click menu)

### Optional tools

Put them next to `markdownXP.exe` or in your `PATH`.

| Tool | Used for |
|---|---|
| [curl](https://curl.se/windows/) | Web images (off by default, enable it in the right-click menu) |
| `rsvg-convert.exe` or `resvg.exe` | SVG images |

The official curl builds need Windows Vista or later. On XP, use an XP-compatible build (see the [curl download page](https://curl.se/download.html)).

Enabling web images makes the viewer contact the servers named in the document.

### Usage

Open a file from the command line, by drag and drop, or with the `O` key. Press Backspace to go back. Right-click for the menu.

```
markdownXP.exe file.md
start /wait markdownXP.exe -e file.md file.html
start /wait markdownXP.exe -e file.md file.pdf
```

### Build

Windows XP (32-bit MinGW with msvcrt):

```
i686-w64-mingw32-gcc -std=c89 -Os -s -march=i586 -mwindows -static-libgcc -Wl,--major-subsystem-version,5,--minor-subsystem-version,1 markdownXP.c -o markdownXP.exe -lgdi32 -lcomdlg32 -lshell32
```

Linux, macOS, BSD (terminal mode, HTML export only):

```
cc -std=c89 markdownXP.c -o markdownXP
./markdownXP file.md
```

### Binary

The released `markdownXP.exe` is compressed with [UPX](https://upx.github.io). Some antivirus programs may flag compressed executables.

### Limitations

- No native SVG support: an external converter is required
- WebP, AVIF, HEIC and JPEG XL images are not supported
- Partial Markdown support: no reference-style links, no syntax highlighting
- PDF export supports Latin characters only, and its links are not clickable

## Français

> État : expérimental. L'interface Windows n'a pas encore été entièrement testée.

### Fonctions

- Rendu proche de GitHub : titres, listes, citations, blocs de code, tableaux
- Liens entre fichiers Markdown et vers les titres, avec retour arrière
- Bouton de copie sur les blocs de code
- Images PNG, JPEG, GIF, BMP et TIFF locales
- Export en HTML et en PDF (A4)
- Choix de la police (clic droit)

### Outils facultatifs

Placez-les à côté de `markdownXP.exe` ou dans le `PATH`.

| Outil | Usage |
|---|---|
| [curl](https://curl.se/windows/) | Images du web (désactivées par défaut, à activer par clic droit) |
| `rsvg-convert.exe` ou `resvg.exe` | Images SVG |

Les versions officielles de curl demandent Windows Vista ou plus. Sous XP, prenez une version compatible (voir la [page de téléchargement de curl](https://curl.se/download.html)).

Si les images web sont activées, le lecteur contacte les serveurs cités dans le document.

### Utilisation

Ouvrez un fichier en ligne de commande, par glisser-déposer ou avec la touche `O`. La touche Retour arrière revient à la page précédente. Le clic droit ouvre le menu.

```
markdownXP.exe fichier.md
start /wait markdownXP.exe -e fichier.md fichier.html
start /wait markdownXP.exe -e fichier.md fichier.pdf
```

### Compilation

Voir les commandes de la section [Build](#build).

### Exécutable

Le `markdownXP.exe` publié est compressé avec [UPX](https://upx.github.io). Certains antivirus peuvent signaler les exécutables compressés.

### Limites

- Pas de lecture native du SVG : un convertisseur externe est nécessaire
- Les images WebP, AVIF, HEIC et JPEG XL ne sont pas prises en charge
- Markdown partiel : pas de liens par référence ni de coloration syntaxique
- Export PDF limité aux caractères latins, sans liens cliquables
