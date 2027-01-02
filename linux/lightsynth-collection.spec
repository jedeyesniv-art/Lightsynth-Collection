# Packages the tree that tools/package_linux.sh made; run linux/build_rpm.sh.
%global debug_package %{nil}
%global __strip /bin/true
%global appdir %{_libdir}/%{name}
# the emulator cores are private
%global __provides_exclude_from ^%{appdir}/.*$

Name:           lightsynth-collection
Version:        2.1
Release:        4%{?dist}
Summary:        Jeff Minter's light synthesizers, playing along to your music
# Programs MIT-0; VICE and Atari800 cores GPL-2; the light synths themselves are Llamasoft's, included with permission
License:        MIT-0 AND GPL-2.0-or-later AND Zlib AND MIT AND LicenseRef-Llamasoft
URL:            https://github.com/jedeyesniv-art/Lightsynth-Collection
Source0:        %{name}-%{version}-tree.tar.gz
Source1:        lightsynth-collection.desktop
Source2:        lightsynth.png
ExclusiveArch:  x86_64
BuildRequires:  desktop-file-utils
# SDL opens these itself
Requires:       pulseaudio-libs%{?_isa}
Requires:       vulkan-loader%{?_isa}
Requires:       libX11%{?_isa} libXext%{?_isa} libXcursor%{?_isa} libXi%{?_isa} libXrandr%{?_isa} libXfixes%{?_isa}
Requires:       libwayland-client%{?_isa} libwayland-cursor%{?_isa} libwayland-egl%{?_isa} libxkbcommon%{?_isa}
Recommends:     libdecor%{?_isa} mesa-vulkan-drivers%{?_isa}

%description
Jeff Minter's light synthesizers from 1984 to 2005 behind one launcher, each
reacting to whatever music the computer plays: Psychedelia (Commodore 64),
Colourspace (Atari 800), Colourspace ST and Trip-A-Tron (Atari ST), the Virtual
Light Machine (Atari Jaguar CD) and VLM-2 (Nuon), and a Lightshow that mixes
them live. Linux port.

%prep
%setup -q -n %{name}

%build

%install
install -d %{buildroot}%{appdir} %{buildroot}%{_bindir}
cp -a . %{buildroot}%{appdir}/
ln -s ../%{_lib}/%{name}/lightsynth %{buildroot}%{_bindir}/%{name}
install -d %{buildroot}%{_docdir}/%{name}
ln -s ../../../%{_lib}/%{name}/manuals %{buildroot}%{_docdir}/%{name}/manuals
install -Dpm 0644 %{SOURCE2} %{buildroot}%{_datadir}/icons/hicolor/256x256/apps/%{name}.png
desktop-file-install --dir=%{buildroot}%{_datadir}/applications %{SOURCE1}

%files
%license licenses/*
%doc README.txt
%{_docdir}/%{name}/manuals
%{_bindir}/%{name}
%{appdir}/
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/256x256/apps/%{name}.png

%changelog
* Fri Jan 01 2027 Local Build <root@localhost> - 2.1-4
- Colourspace ST and Trip-A-Tron: open the menu from the keyboard (Esc, Shift + Esc)

* Fri Jan 01 2027 Local Build <root@localhost> - 2.1-3
- Add the Psychedelia and VLM manuals, and the Trip-A-Tron and Jaguar CD PDFs
- Link the manuals from the documentation folder

* Fri Jan 01 2027 Local Build <root@localhost> - 2.1-2
- Hear the music: build the PulseAudio capture in

* Fri Jan 01 2027 Local Build <root@localhost> - 2.1-1
- First Linux package: six light synths, the launcher and the Lightshow
