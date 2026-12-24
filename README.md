<div align="center">

<img src="resources/icons/arachnel-github.svg" width="128" alt="Arachnel logo" />

<h1>Sprout</h1>

<p>
  <a href="README.md"><img src="https://img.shields.io/badge/README-English-8E8E93?style=for-the-badge&labelColor=161618" alt="English README"></a>
  <a href="README.ru.md"><img src="https://img.shields.io/badge/README-Русский-8E8E93?style=for-the-badge&labelColor=161618" alt="Russian README"></a>
</p>

<p>
  <a href="https://hosted.weblate.org/engage/arachnel/">
    <img src="https://hosted.weblate.org/widget/arachnel/application/svg-badge.svg" alt="Translation status">
  </a>
  <a href="docs/badges/virustotal-latest.json">
    <img src="https://img.shields.io/endpoint?url=https://raw.githubusercontent.com/BadKiko/Arachnel/master/docs/badges/virustotal.json&style=for-the-badge" alt="VirusTotal">
  </a>
  <img src="https://img.shields.io/badge/AI-assisted-8E8E93?style=for-the-badge&labelColor=161618" alt="AI assisted">
</p>

<br>

<img src="docs/readme-carousel.svg" width="960" alt="Arachnel UI previews">

</div>

<br>

<img src="images/demo.gif" width="800" alt="Arachnel demo — catalog, downloads, library">


This is my fork of Arachnel, all credits go to the original author. My fork is focused on personal use, and improves stability and game compatibility (tested on Linux and Windows). I have moderate coding experience, but this was my first attempt at steam emulation, so it is very heavily vibe coded, so it may be wise to check things over.

Also, in-app I renamed it to Sprout, as Arachnel is a rather ominous name.

Builds: [Releases](https://github.com/PossumLover/StableArachnel/releases)

Bugs/ideas: [Issues](https://github.com/PossumLover/StableArachnel/issues)

Build from source: [CONTRIBUTING.md](CONTRIBUTING.md)

Switching between UC-ONLINE2, Online Fix and original files is covered in the [compatibility guide](docs/compatibility.md).

TorBox setup and protected Hydra catalogs: [download guide](docs/torbox-hydra.md)

## Mods

[Workshop, local mods, backups and profiles](docs/mods.md)

## Denuvo on Linux

Linux builds can run Proton games through the optional
[Artitux](docs/denuvo-artitux.md) runtime for Denuvo and Artifact-protected
releases. Games the catalog marks **DRM** use it by default once enabled, and
the setup card can install the Artitux kernel module with DKMS.

## Plugins

Arachnel doesn't ship a game catalog. A plugin is a small add-on that talks to a source, fills Catalog, and handles download, install, and Play.

### Install from the app

1. Open **Settings → Plugins → Plugin store**
2. Install a plugin from the list (recommended ones are at the top)
3. Games show up in **Catalog**

You can also use **Install from file…** if you already have a `.arach` package. First launch walks through the same store list.

