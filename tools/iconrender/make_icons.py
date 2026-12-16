# Renders the icons for Ashan's own items and the type icons DM has no art for. Output: ashanui_art/icons + models.txt
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from render import render
M = '/mnt/user-data/uploads/Meshes--Might and Magic'
OUT = '/home/claude/ashanui_art'
os.makedirs(OUT + '/icons', exist_ok=True)
models = [  # (mesh path under Meshes\, flags)
    ('Might and Magic\\Armor\\StonehelmGuard\\StonehelmGuardCuirass_0.nif', ''),
    ('Might and Magic\\Armor\\StonehelmGuard\\StonehelmGuardCoif_1.nif', ''),
    ('Might and Magic\\Armor\\StonehelmGuard\\StonehelmGuardGauntlets_0.nif', 'pair'),
    ('Might and Magic\\Armor\\StonehelmGuard\\StonehelmGuardBoots_0.nif', 'pair'),
    ('Might and Magic\\Armor\\StonehelmGuard\\StonehelmGuardHelmet_0.nif', ''),
    ('Might and Magic\\Weapons\\SilverSword.nif', 'weapon'),
]
lines = []
for path, fl in models:
    src = os.path.join(M, *path.split('\\')[1:])
    name = os.path.splitext(path.split('\\')[-1])[0].lower() + '.png'
    size = render(src, OUT + '/icons/' + name, weapon=fl == 'weapon', pair=fl == 'pair')
    lines.append(path.lower() + '=' + name)
    print(name, size)
open(OUT + '/icons/models.txt', 'w').write('# meshes path = icon file (written by the offline icon renderer)\n' + '\n'.join(lines) + '\n')
# type icons for helmets / gloves / boots (Dark Messiah's sheet has none)
for t, path, fl in [('type_head', 'Armor/StonehelmGuard/StonehelmGuardHelmet_0.nif', ''), ('type_hands', 'Armor/StonehelmGuard/StonehelmGuardGauntlets_0.nif', 'pair'),
                    ('type_feet', 'Armor/StonehelmGuard/StonehelmGuardBoots_0.nif', 'pair')]:
    print(t, render(os.path.join(M, path), OUT + '/art/items/' + t + '.png', pair=fl == 'pair'))
