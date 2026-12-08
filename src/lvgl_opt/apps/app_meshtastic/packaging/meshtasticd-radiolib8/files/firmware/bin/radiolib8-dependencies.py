"""Apply the reviewed Portduino GPIO/SPI changes before compiling the framework."""
import subprocess
import sys
from pathlib import Path

Import("env")

framework = env.PioPlatform().get_package_dir("framework-portduino")
if not framework:
    raise RuntimeError("RadioLib 8: PlatformIO has not installed framework-portduino")
support = Path(env.subst("$PROJECT_DIR")) / "bin" / "radiolib8-support"
subprocess.run(
    [sys.executable, str(support / "apply.py"), "--framework-only", "--framework", framework],
    check=True,
)


def patchRadioLibModule(buildEnv, node):
    source = Path(node.srcnode().get_abspath())
    if source.name != "Module.cpp" or source.parent.name != "src":
        return node
    library = source.parent.parent
    properties = library / "library.properties"
    if not properties.is_file():
        return node
    values = properties.read_text(encoding="utf-8").splitlines()
    if "name=RadioLib" not in values:
        return node
    subprocess.run(
        [sys.executable, str(support / "apply.py"), "--radiolib", str(library)],
        check=True,
    )
    return node


# Libraries are installed after PRE scripts; middleware runs before object creation.
env.AddBuildMiddleware(patchRadioLibModule)
