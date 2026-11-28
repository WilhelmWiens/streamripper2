%global _version 1.64.6.2

Name:           streamripper
Version:        %{_version}
Release:        1%{?dist}
Summary:        Record Shoutcast and Icecast streams
License:        GPL-2.0-only
URL:            https://streamripper.sourceforge.net/
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  pkgconfig(glib-2.0)
BuildRequires:  pkgconfig(libavformat)
BuildRequires:  pkgconfig(libavcodec)
BuildRequires:  pkgconfig(libavutil)
Requires:       glib2
Requires:       ffmpeg-libs

%description
Streamripper records Shoutcast and Icecast-compatible streams in their native
format and can split tracks using stream metadata and silence detection.

%prep
%setup -q

%build
%make_build

%install
rm -rf %{buildroot}
install -D -m 0755 streamripper %{buildroot}%{_bindir}/streamripper
install -D -m 0644 streamripper.1 %{buildroot}%{_mandir}/man1/streamripper.1

%files
%license COPYING
%doc README CHANGES THANKS
%{_bindir}/streamripper
%{_mandir}/man1/streamripper.1*

%changelog
* Sat Nov 28 2026 Streamripper contributors - 1.64.6.2-1
- Package Streamripper for RPM-based distributions.
