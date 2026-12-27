"""Generate locally, check the artifacts, and run them without deploying."""
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from threading import Thread

root = Path(__file__).resolve().parents[2]
compiler = Path(os.environ.get("ALGODOWN_COMPILER", root / "algodown/build/algodown")).resolve()
sorting = (root / "docs/examples/algorithms/02_sorting.md").read_text()
answer = sorting.split("## Output")[1].split("```text\n")[1].split("```")[0]


def run(*cmd, cwd=None, fail=False):
    result = subprocess.run(cmd, cwd=cwd, text=True, capture_output=True, timeout=100)
    if bool(result.returncode) != fail:
        raise AssertionError(f"{cmd}\n{result.stdout}\n{result.stderr}")
    return result.stdout


def check_page(work, folder):
    page = (folder / "index.html").read_text()
    assert 'src="./sorting.js"' in page and "console" in page
    assert run("node", "sorting.js", cwd=folder) == answer
    if sys.platform != "darwin" or not shutil.which("swiftc"):
        print("WebKit page execution skipped. Requires Swift and macOS.")
        return
    reader = work / "reader"
    run("swiftc", root / "algodown/tests/data/browser.swift", "-o", reader)
    handler = partial(SimpleHTTPRequestHandler, directory=folder)
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            actual = run(reader, f"http://127.0.0.1:{server.server_port}/index.html")
            assert actual == answer, actual
        finally:
            server.shutdown()
    print("WebKit displayed the expected output.")


def check_esp(work, folder):
    main = folder / "esp32/main"
    assert "project(sorting)" in (folder / "esp32/CMakeLists.txt").read_text()
    config = (main / "CMakeLists.txt").read_text()
    assert "-Dmain=algodown_main" in config and "app_main.c" in config
    (work / "driver.c").write_text("void app_main(void);\nint main(void) { app_main(); return 0; }\n")
    run("cc", "-std=c11", "-fwrapv", "-ffp-contract=off", "-Dmain=algodown_main", "-c",
        folder / "sorting.c", folder / "mdc.c", cwd=work)
    run("cc", "sorting.o", "mdc.o", main / "app_main.c", "driver.c", "-lm", "-o", "host", cwd=work)
    assert run(work / "host") == answer
    print("ESP32 wrapper ran on the host. Board and ESP-IDF build are separate checks.")


def check_job(folder):
    job = folder / "k8s/job.yaml"
    text = job.read_text()
    assert "kind: Job" in text and "runAsNonRoot: true" in text and "readOnlyRootFilesystem: true" in text
    import yaml
    job_data = yaml.safe_load(text)
    assert job_data["apiVersion"] == "batch/v1" and job_data["kind"] == "Job"
    pod = job_data["spec"]["template"]["spec"]
    assert pod["restartPolicy"] == "Never"
    container, = pod["containers"]
    assert container["image"] == job_data["metadata"]["name"] + ":latest"
    assert container["securityContext"]["allowPrivilegeEscalation"] is False
    assert container["resources"]["limits"] == {"cpu": "1", "memory": "512Mi"}
    assert container["resources"]["requests"] == {"cpu": "100m", "memory": "128Mi"}
    if folder.name == "pipeline":
        mount, = container["volumeMounts"]
        volume, = pod["volumes"]
        assert mount["readOnly"] and mount["mountPath"] == "/data" and mount["name"] == volume["name"]
        assert volume["configMap"]["name"] == job_data["metadata"]["name"] + "-inputs"
    if os.environ.get("ALGODOWN_JOB_SCHEMA"):
        assert Path(os.environ["ALGODOWN_JOB_SCHEMA"]).is_file()
        print(run("kubeconform", "-strict", "-summary", "-schema-location",
                  os.environ["ALGODOWN_JOB_SCHEMA"], job).strip())
    else:
        print("Job schema check skipped. Set ALGODOWN_JOB_SCHEMA to a local schema file.")


def check(work):
    doc = work / "trié.md"

    def place(platform, language=None, source=sorting):
        extra = f"runs on: {platform}\n"
        if language:
            extra += f"language: {language}\n"
        doc.write_text(source.replace("\n---\n", "\n" + extra + "---\n", 1))

    def build(name, *args):
        folder = work / name
        run(compiler, "build", doc, *args, "-o", folder)
        return folder

    for platform, language, reason in [("esp23", None, "esp32"), ("esp32", "rust", "doesn't run"),
                                       ("browser", "python", "javascript"), ("container", "glsl", "Linux")]:
        place(platform, language)
        diagnostic = json.loads(run(compiler, "check", "--json", doc, fail=True))["diagnostics"][0]
        assert diagnostic["line"] == (4 if language else 3), diagnostic
        assert reason in str(diagnostic), diagnostic
    for platform in ("any", "desktop", "server", "browser", "esp32", "Raspberry Pi", "container", "k8s"):
        place(platform)
        assert "test passed" in run(compiler, "test", doc, "-o", work / "runs")
        folder = build(platform)
        if platform == "browser":
            check_page(work, folder)
        if platform == "esp32":
            check_esp(work, folder)
        if platform == "k8s":
            check_job(folder)
    place("raspberry-pi")
    for language in ("c", "cpp", "rust", "go", "python"):
        folder = build("board " + language, "--target", language)
        run("make", "-s", cwd=folder)
        assert run("make", "-s", "run", cwd=folder) == answer
    place("docker")
    for target in ("c cpp go rust java python javascript typescript csharp ruby php perl bash lua julia "
                   "r swift dart powershell").split():
        folder = build("image " + target, "--target", target)
        docker = (folder / "Dockerfile").read_text()
        assert "USER 10001:10001" in docker and docker.startswith("FROM ")
        assert json.loads(docker.split("ENTRYPOINT ")[1])
        files = {f.name for f in folder.iterdir()} - {"Dockerfile", ".dockerignore"}
        assert set((folder / ".dockerignore").read_text().splitlines()) == {"*", *("!" + f for f in files)}
    place("desktop", "c")
    both = build("both", "--deploy", "makefile,kubernetes", "--profile", "fast")
    assert "-O3" in (both / "Makefile").read_text() and "-O3" in (both / "Dockerfile").read_text()
    check_job(both)
    run(compiler, "build", doc, "--deploy", "nonsense", "-o", work / "invalid", fail=True)
    assert not (work / "invalid").exists()
    meters = (root / "algodown/tests/data/meters/spec.md").read_text()
    place("kubernetes", source=meters)
    pipeline = build("pipeline")
    assert "sqlite" in (pipeline / "Dockerfile").read_text()
    assert "configMap:" in (pipeline / "k8s/job.yaml").read_text()
    check_job(pipeline)
    print("8 profiles, 5 Makefiles, 3 Job checks and 19 Dockerfile layouts passed. Images were not built.")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="algodown platforms ") as temp:
        check(Path(temp))
