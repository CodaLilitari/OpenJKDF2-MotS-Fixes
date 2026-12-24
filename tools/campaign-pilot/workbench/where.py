"""Where the workbench finds things.

OPENJKDF2_PILOT_WORK   the --work folder of campaign_pilot.py: maps/, files/ (Jedi Knight), files-jkm/ (Mysteries of the Sith)
NAVDIR                 other maps than those in there
OLDMAPS                for cmpdeck.py and nearpt.py: maps of an earlier survey to compare with"""
import os, re
HERE = os.path.dirname(os.path.abspath(__file__))
WORK = os.environ.get('OPENJKDF2_PILOT_WORK') or os.path.expanduser('~/.cache/openjkdf2-campaign-pilot')


def maps():
    return os.environ.get('NAVDIR') or WORK + '/maps'


def files(level):
    """the unpacked game files of the game this level belongs to"""
    return WORK + ('/files-jkm/' if re.match(r's\d', os.path.basename(level)) else '/files/')


def pair():
    """the folders to compare: an earlier survey, if one is named, and the present one"""
    return [d for d in (os.environ.get('OLDMAPS'), maps()) if d]
