# RadioLib

Source: https://github.com/jgromes/RadioLib

Version: **8.0.0**, tag commit `72be77dafe64ed10d8ade01b59744f684accf21c`.

`RadioLib/src`, `CMakeLists.txt`, `library.properties` and `license.txt` are copied
unchanged from that release. RadioLib is MIT licensed; see `RadioLib/license.txt`.
The application supplies its own Linux HAL; it does not link to `app_lora/lora_lib`.
RadioLib 8 uses C++20 and integer Hz for frequency and bandwidth. The UI still
displays MHz/kHz; the backend converts those units before calling RadioLib.
