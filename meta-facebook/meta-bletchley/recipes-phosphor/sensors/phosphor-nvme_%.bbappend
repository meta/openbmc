# Bletchley and Bletchley 1.5 only: this layer is in those two build
# templates and in no other machine's, so no other platform takes
# this patch. The daemon caches the drive identity instead of
# rereading the long serial block on every poll, and it publishes a
# first reading at startup.
#
# bletchley15/ holds the Bletchley 1.5 config: a 60-second poll with
# one retry. This directory comes before lf-master's in FILESPATH, so
# these two files replace lf-master's bletchley15 copies, and
# Bletchley keeps its own lf-master files. Keep the two files together:
# the rewrite script regenerates the json from ExecStartPre.
#
# Drop the patch here once it lands in phosphor-nvme and the recipe's
# SRCREV catches up. The daily yocto sync rebases the patch, but it
# does not touch bletchley15/, which hides any lf-master change to
# those two files. So as soon as lf-master changes either file, diff
# the copies, keep only what this config still needs, and drop
# bletchley15/ once lf-master carries it. Remove this bbappend when
# nothing is left in it.
FILESEXTRAPATHS:prepend := "${THISDIR}/${BPN}:"

SRC_URI:append = " \
    file://0001-nvme_manager-read-the-drive-identity-once-not-every-.patch \
"
