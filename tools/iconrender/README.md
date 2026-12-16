# Offline icon renderer

Draws an item's world model (Skyrim SE NIF, BSTriShape incl. skinned partitions) as a transparent inventory icon:
textured, lit from the upper left, weapons stood upright, gloves/boots pulled together (`--pair`).

    python render.py out.png path/to/model.nif [--weapon] [--pair]

`make_icons.py` renders Ashan's items and writes `AshanUI/icons/models.txt` (mesh path = icon file); AshanCore reads
that index and uses the rendered icon for any item whose world model is listed, else the type icon.
