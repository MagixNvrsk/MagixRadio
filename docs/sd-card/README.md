# microSD card (optional)

The radio works without a card. Insert a FAT32-formatted microSD card to enable:

| On the card | Purpose |
|---|---|
| `my_stations.csv` | Your own stations. They appear under **Search → My stations (SD)**. A sample file is included in this folder. |
| `radio/` | An expanded station database. When present, the radio uses it instead of the built-in database. |
| `radio_mundial_ajustes.json` | Automatic backup of your favourites and settings. They are restored after reflashing the board. |

## Build an expanded station database (`radio/`)

On your computer, from the project folder, run:

```bash
python tools/build_stations.py --destino sd --max 100 --probar
```

This creates `sd/radio/` with up to 100 verified stations per country. Copy the `radio` folder to the root of the microSD card.

## PC simulator

The project's `sd/` folder acts as the card. If it exists, the simulator behaves as if a card is inserted. Remove or rename it to test without a card.
