Name: quaybolt
Version: @VERSION@
Release: 1%{?dist}
Summary: Linux game launcher for Genshin Impact and Honkai: Star Rail
License: GPL-3.0-only AND MIT
Requires: tar, unzip, ca-certificates, qt6-qtbase-gui
%global debug_package %{nil}

%description
Quaybolt manages game installations, updates and voice packs on Linux.

%install
mkdir -p %{buildroot}
cp -a /stage/usr %{buildroot}/

%files
/usr/bin/quaybolt
/usr/share/applications/quaybolt.desktop
/usr/share/icons/hicolor/512x512/apps/quaybolt.png
/usr/share/doc/Quaybolt/
