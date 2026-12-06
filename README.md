gazelle-installer
============

A customizable GUI installer for antiX Linux and MX Linux

The gui is customizable through modification of the gazelle-installer-data package.

Customizable features include:

* Project Name
* Project Version
* Default Min. and Recommended Drive size
* Override for installing to target partition on same drive as boot partition (for from=iso installs)

And a few other niceties.  Installer text boxes will display text modified per the variables shown
in the installer.conf file of gazelle-installer-data.

Services to show in the Services tab are also configurable through services.list, and Descriptions support localizations.

Services tab supports sysVinit enable/disable actions and systemd systemctl enable/disable actions, depending on init system in use.

See gazelle-installer-data services.list and installer.conf for instructions on configuration options.

installer.conf can also be read from /etc/gazelle-installer-data/installer.conf.  this file will take precdence.  all values must be in the file.

gazelle-installer is maintained by the MX Linux and antiX Linux Projects.

Development Notes
-----------------
The installer source code is stored in a version control repository that uses branches.

Run `./build.sh all` from the repository root to build `_build_/Release/minstall`.
In Qt Creator, select the `IDE` CMake preset to build under `_build_/IDE/`.

### Adding a wizard page

Every wizard page is defined in C++ in its owning module. To change a label,
field order, default or rule, start with the module below.

| Pages | Module |
| --- | --- |
| Splash, Terms, Tips, Installation complete | `MInstall::setupInstallerPages()` |
| Installation type and automatic layout | `AutoPart` |
| Replace an existing installation | `Replacer` |
| Choose partitions and installation confirmation | `PartMan` |
| Disk encryption | `Crypto` |
| Boot loader, Swap | `BootMan`, `SwapMan` |
| Network, Localization, Services, User Accounts, Existing Home Directory | `Oobe` |

1. Define the fields and a `ui::FormPage` in the owning module. The order of
   `page.fields` is the display order. For example, `Oobe::setupNetworkPage()`
   in `oobe.cpp` lists the fields and sets their defaults, help and validation.
   The fields are members of `Oobe`, so both views use the same values.
   Choose the field kind with a factory such as `FormField::text` or
   `FormField::checkBox`. Their first argument is the saved config key.
   Keep that key when changing labels or moving fields. Buttons take a widget
   name for lookups and passwords can load a legacy value without saving it.
   Use `page.checkInput` for live checks that control whether Next is enabled.
   Use `page.validateForward` for checks or confirmations that should run only
   when advancing. Its `automatic` argument identifies unattended runs.
2. Add the page at its wizard position in `Wizard::Step` in `wizardsteps.h`.
   The lowercase identifier becomes its `--test-page` name.
3. Register the page in `MInstall::registerPages()`. An ordinary form needs
   only `.page`. Set `.traits` on the registration to change navigation buttons,
   terminal confirmation keys, or the progress display. Services uses entry and exit callbacks
   to accept or discard edits. The registry builds the appropriate view and
   handles navigation for both frontends. Add the page title to
   `checkPageTitles()` in `tests/wizard.cpp` and cover any new navigation branch.

The standard renderers handle text, masked passwords, numbers, checkboxes,
choices, actions, documents and read-only trees. The partition editor has
custom Qt and terminal views that edit the same `PartMan` model. Both run the
same partition checks and display the resulting plan on Confirmation.

Preview a page with `minstall --pretend --test-page network`. Add `--tui`
for the terminal interface. Use disposable storage for end-to-end installation
tests. To check page registration and navigation in Qt and TUI, run:

```sh
cmake --preset default -DBUILD_TESTING=ON
cmake --build --preset default --target test-wizard
ctest --preset default
```

### Master branch
The master branch is for the newest installer. Code in this branch is in a working state, and is for the latest stable MX Linux and antiX Linux release.\
It is not guaranteed to be compatible with an earlier version of MX Linux or antiX Linux, but if you're lucky, it just might work.

### Release branches
A release branch will be named after the Debian code name it is associated with. A release branch contains the latest version of the installer designed for that release.\
Code in a release branch is meant for versions of MX Linux or antiX Linux based on the Debian release with that code name.
#### Future release
Code in a branch marked with a future Debian code name are destined for a future release. They are likely to work with the absolute most current version of MX and antiX, but there is no guarantee here, especially once an alpha or beta version of antiX or MX Linux becomes available.

### Feature branches
Features that require significant amounts of work before it is ready for at least beta testing, should be developed in a feature branch.\
Code in this branch should not be used for anything other than testing the latest features. It may not even compile, let alone work.

Versioning
----------
Because both MX Linux and antiX Linux use packages with slightly different version numbers, both of which are date-based, this versioning scheme identifies the state of the common code base in this repository.

### Version 6 (MX and antiX 25)
Now uses Qt 6, and will no longer compile with Qt 5.\
Build system migrated from qmake to CMake.\
Significant changes to minstall(ed).conf configuration files, incompatible with previous versions.\
Major performance improvements to MD5 check, which now runs concurrently with information gathering.\
Support for dual drives (system and home) setup in regular installation.\
Added tool to replace an existing MX Linux or antiX Linux installation (designed for regular installs).\
Swap space configuration moved to separate page, which now includes zram swap settings.\
Improved secure boot support for GRUB.\
Added boot loader optimization settings.\
Added --advanced option to display boot loader page (and other settings) even on regular installs.

### Version 5 (MX and antiX 23)
Many partition manager fixes and improvements. Support for virtual devices (eg LUKS or LVM).\
Swap file and hibernation support, and Btrfs improvements.\
Integrated installation media MD5 checker which runs at the start.
#### Version 5.4
Make installer.conf consistent and take advantage of sections.
#### Version 5.3
Many improvements such as UX improvements, customisability of logos, reliability of the installed OS on solid state media, see commit history for details.\
Since there are so many updates, why not. New year, new version.
#### Version 5.2
Allow the installer to compile with Qt 6. Since this is not a major re-write, no major version increment.\
MX Linux 10th anniversary special: 5×2=10
The start of a consistent semantic version numbering scheme for the common gazelle-installer code base.

### Version 4 (MX and antiX 21)
New partition manager core, which replaces the older restrictive approach.\
Not formally identified as version 4.

### Version 3 (MX and antiX 19)
Fused the two window components as one, and several resource usage improvements.\
Various partition detection, management and auto-mount improvements.\
Not formally identified as version 3.

### Version 2 (MX 18.4 and antiX 19-a1)
Major GUI update (time saver) to allow information to be entered while the image is.

### Version 1
The original gazelle installer (as of this repository), along with a few extras.\
Not formally identified as version 1.
