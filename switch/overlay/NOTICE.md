# LocalBox Tesla overlay

This overlay is distributed under GNU GPL v2 (see LICENSE), using
[libtesla](https://github.com/WerWolv/libtesla) by WerWolv and contributors,
commit `f766e9b607a05e9756843cbd62b3bfb98be1646c`.
The Makefile is adapted from WerWolv/Tesla-Template,
commit `241558db2dc009a213d784d291b2547f1f148ef2`.

`build.sh` changes libtesla's fixed palette constants into mutable inline variables
in a generated copy so the overlay can follow the system theme. All other libtesla
code remains unchanged. Dependencies are fetched into `switch/build/deps`.

Requires [nx-ovlloader](https://github.com/WerWolv/nx-ovlloader) and
[Tesla Menu](https://github.com/WerWolv/Tesla-Menu), installed separately.
