%global pkg_name gazelle-installer

Name:       %{pkg_name}
Version:    26.06
Release:    1%{?dist}
Summary:    Customizable GUI installer ported from MX Linux and antiX

License:    Apache-2.0
URL:        https://github.com/gazelle-installer
Source0:    %{url}/%{pkg_name}/archive/refs/tags/v%{version}.tar.gz

# os-prober is not available in Fedora - GRUB integration skips it
# zxcvbn not available in Fedora - password strength estimation disabled

BuildRequires: cmake
BuildRequires: ninja-build
BuildRequires: gcc-c++
BuildRequires: qt6-qtbase-devel >= 6.8
BuildRequires: qt6-linguist
BuildRequires: qt6-qttools-devel
BuildRequires: qt6-qtsvg-devel
BuildRequires: ncurses-devel
BuildRequires: chrpath

Requires:  qt6-qtbase       >= 6.8
Requires:  qt6-qtsvg
Requires:  dosfstools
Requires:  gdisk
Requires:  grub2-tools
Requires:  grub2-efi-x64    %{_isa}
Requires:  parted
Requires:  ncurses-libs
Requires:  polkit
Requires:  polkit-qt6-1

# Optional runtime features
Recommends: cryptsetup
Recommends: gparted
Recommends: partitionmanager

%description
Gazelle Installer is a Qt 6 GUI installer originally developed for MX Linux
and antiX. It provides partitioning (MBR/GPT), encryption (LUKS), bootloader
(GRUB) setup, and user/session configuration through an intuitive graphical
interface. This package adapts the installer for Fedora-based systems.

Fedora-specific adaptations:
- Disables zxcvbn password strength estimation (not packaged on Fedora)
- Drops os-prober dependency (removed from Fedora)
- Detects Fedora live media via /run/rootfsbase
- Ships oobe.service for first-boot wizard (systemd, not sysvinit)
- locales.template installed to /usr/share/gazelle-installer/

%prep
%autosetup -n %{pkg_name}-v%{version}

%build
cmake -B build -G "Ninja Multi-Config" \
    -DCMAKE_INSTALL_PREFIX=%{_prefix} \
    -DCMAKE_INSTALL_LIBDIR=%{_libdir} \
    -DCMAKE_BUILD_TYPE=None \
    -DUSE_ZXCVBN=OFF \
    -DGAZELLE_VERSION_SOURCE=tag \
    -DGAZELLE_VERSION_TAG="%{version}" \
    .
cmake --build build --config Release

%install
# Binary and library
install -Dpm 0755 "build/Release/minstall"          "%{buildroot}%{_bindir}/minstall"
install -Dpm 0755 "build/qtui/Release/libqtui.so"   "%{buildroot}%{_libdir}/libqtui.so"

# Strip build-directory RPATH from the binary
chrpath -d "%{buildroot}%{_bindir}/minstall" 2>/dev/null || :

# Scripts
install -Dpm 0755 "scripts/minstall-launcher"   "%{buildroot}%{_bindir}/minstall-launcher"
install -Dpm 0755 "scripts/oobe.sh"             "%{buildroot}%{_bindir}/oobe.sh"
install -Dpm 0755 "scripts/guess-hwclock"       "%{buildroot}%{_bindir}/guess-hwclock"

# Desktop file
install -Dpm 0644 "minstall.desktop" "%{buildroot}%{_datadir}/applications/minstall.desktop"

# Data file
install -Dpm 0644 "locales.template" "%{buildroot}%{_datadir}/%{pkg_name}/locales.template"

# Polkit policy
for policy in polkit/*.policy; do
    install -Dpm 0644 "$policy" "%{buildroot}%{_datadir}/polkit-1/actions/$(basename "$policy")"
done

# Translations
for qm in build/*.qm; do
    [ -f "$qm" ] || continue
    install -Dpm 0644 "$qm" "%{buildroot}%{_datadir}/%{pkg_name}/locale/$(basename "$qm")"
done

# Man page
install -Dpm 0644 "man/minstall.1" "%{buildroot}%{_mandir}/man1/minstall.1"

# Docs
install -Dpm 0644 "LICENSE" "%{buildroot}%{_licensedir}/%{pkg_name}/LICENSE"
install -Dpm 0644 "NOTICE"  "%{buildroot}%{_licensedir}/%{pkg_name}/NOTICE"

# Desktop shortcut for new users on live media
mkdir -p "%{buildroot}%{_sysconfdir}/skel/Desktop"
ln -s "%{_datadir}/applications/minstall.desktop" \
    "%{buildroot}%{_sysconfdir}/skel/Desktop/Installer.desktop"

# OOBE systemd service
install -Dpm 0644 "service/oobe.service" "%{buildroot}%{_unitdir}/oobe.service"

%check
# No automated tests yet — verify the binary was built and linked
test -x "%{buildroot}%{_bindir}/minstall"
ldd "%{buildroot}%{_bindir}/minstall" > /dev/null 2>&1

%post
# Enable oobe service on new installs (for first-boot wizard on live media)
if [ $1 -eq 1 ]; then
    systemctl enable oobe.service 2>/dev/null || :
fi

%preun
if [ $1 -eq 0 ]; then
    systemctl disable oobe.service 2>/dev/null || :
fi

%files
%license LICENSE NOTICE
%doc README.md
%{_bindir}/minstall
%{_bindir}/minstall-launcher
%{_bindir}/oobe.sh
%{_bindir}/guess-hwclock
%{_libdir}/libqtui.so
%{_datadir}/applications/minstall.desktop
%dir %{_datadir}/%{pkg_name}/
%{_datadir}/%{pkg_name}/locales.template
%dir %{_datadir}/%{pkg_name}/locale/
%{_datadir}/%{pkg_name}/locale/*.qm
%{_datadir}/polkit-1/actions/org.mxlinux.pkexec.minstall-launcher.policy
%{_mandir}/man1/minstall.1*
%config(noreplace) %{_sysconfdir}/skel/Desktop/Installer.desktop
%{_unitdir}/oobe.service

%changelog
* Sat Jun 20 2026 Adrian <adrian@mxlinux.org> - 26.06-1
- Initial Fedora package (based on Debian/Arch packaging)
- Disabled zxcvbn (not packaged for Fedora)
- Dropped os-prober dependency (not available on Fedora)
- Dropped sysvinit oobe init script (Fedora uses systemd; ships oobe.service instead)
- locales.template moved to %%{_datadir}/%%{pkg_name}/ (was /usr/share/antiX/)
- Fedora live detection via /run/rootfsbase (minstall-launcher, C++ live paths)
- root partition label set to rootFEDORA when booted from Fedora LiveOS
