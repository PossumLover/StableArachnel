#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace arachnel::core::artitux {

struct Source {
    const char* path;
    qsizetype size;
    const char* sha256;
    bool matches(const QByteArray& data) const;
};

inline constexpr auto version = "1.1.10";
inline constexpr Source installer = {
    "install.sh", 32920, "da0f892a84dd66e4bdb35e6340332609877b7e9503d49bdf8e803c63dd44f664"};
inline constexpr Source library = {"Artitux.so", 182440,
    "1b0b10e833898efd04c842c526c9f007b8fe17b019f83758adda2ef8e4c8fd1d"};
inline constexpr Source makefileV1110 = {
    "Makefile", 1997, "9c40d40b8154eec1287eb392796f8db5cc2c49ead28a116075415586085f614c"};

inline const QVector<Source> moduleFiles = {
    {"artitux_kmod.h", 1429,
     "42c1098dd692ec4d0e01921733e5f28d464288ef725500a943a2944c873ac509"},
    {"main.c", 43276,
     "2a5bdc6ad0fdcec15c42ee6153f2ce16e697dd0e6fab3854283afb6af4e37ef5"},
    makefileV1110,
    {"dkms.conf", 280,
     "03bd6393b989dbfbe043eee8bcaad3ffa3da1690c59a001e8c1617831227d5a4"},
    {"install-dkms.sh", 6345,
     "70ebe890a7893df629f511164789822749208f5c0c8948dcc01d31d846b15198"},
    {"modules-load.d/artitux.conf", 13,
     "920c0316c85382fdce61f689adefcfe8f2c0dc3b37a9073c4b49701a04af655c"},
};

// Retain older audited uninstall targets when upgrading the install manifest.
inline constexpr Source removalMakefiles[] = {makefileV1110};

QString moduleStagingScript(const QVector<Source>& files);
QByteArray pinnedInstaller(QByteArray script);

} // namespace arachnel::core::artitux
