# gmega

Escena de acción retro estilo *Mega Man* (NES) en **C puro TrueColor (24-bit)** con paleta **Gruvbox Material** (`#282828`), solo ASCII y sin flags.

![gmega](assets/preview.png)

## Compilar e instalar

```bash
make
make install   # instala en ~/.local/bin/gmega
```

## Uso

```bash
gmega
```

Un héroe estilo Mega Man corre por un escenario industrial nocturno disparando automáticamente (con disparos normales y cargados `==O`) y saltando ante enemigos y proyectiles: cascos *met*, bots soldados, drones voladores y mini-tanques acorazados.

## Controles en vivo

- `f` / `Enter`: disparo cargado manual
- `w` / `↑` / `k`: saltar
- `Space` / `p`: pausar / reanudar
- `r`: regenerar
- `q` / `Esc` / `Ctrl+C`: salir
