# Cómo obtener el VST3 para Windows con GitHub (sin instalar nada para compilar)

1. Descomprimí el zip en una carpeta.
2. Entrá a github.com, creá una cuenta si no tenés y tocá **New repository**. Nombre: `songe-studio`.
   Elegí Public o Private y tocá **Create repository**.
3. En la página del repositorio vacío tocá **uploading an existing file**.
4. Arrastrá TODO el contenido de la carpeta (no la carpeta contenedora): `CMakeLists.txt`, `README.md`,
   `Source`, `Assets`, `Tests`, `.github`. Tocá **Commit changes**.
5. Revisá que en el repositorio aparezca la carpeta `.github`. Si no aparece: **Add file > Create new file**,
   escribí como nombre `.github/workflows/build.yml`, pegá el contenido de ese archivo (abrilo con el Bloc de notas)
   y tocá **Commit changes**.
6. Abrí la pestaña **Actions**. Vas a ver "Compilar SONGE STUDIO" ejecutándose (si no arrancó: entrá ahí y tocá
   **Run workflow**). Suele tardar varios minutos.
7. Cuando Windows tenga el tilde verde, abrí esa ejecución y bajá hasta **Artifacts**.
   Descargá `SONGE-STUDIO-Windows`.
8. Descomprimilo. Copiá la carpeta completa `VST3\SONGE STUDIO.vst3` a `C:\Program Files\Common Files\VST3\`.
9. FL Studio: **Options > Manage plugins > Find installed plugins**. Aparece como SONGE STUDIO (efecto);
   cargalo en un canal del mixer.

**Si sale una X roja:** abrí la ejecución, entrá al paso que falló, copiá las últimas líneas del error y pegámelas en el chat.

El trabajo de macOS es independiente; si falla y usás Windows, ignoralo.
Los repositorios privados tienen minutos gratuitos limitados en Actions; macOS consume bastante más que Windows.
