# Homebrew reads this folder when this repository is a tap. How to install: docs/install.md
class Algodown < Formula
  desc "Turn one Markdown algorithm spec into tested code in many languages"
  homepage "https://github.com/AyansProjects/algodown"
  url "https://github.com/AyansProjects/algodown/archive/refs/tags/v0.1.0-alpha.1.tar.gz"
  sha256 "99cf0b90dbf495c0ba70dbff22067abcf6f2987fe2202486c469ad1c77202a2f"
  license "MIT"

  livecheck do
    url :stable
    regex(/^v?(\d+(?:\.\d+)+(?:-(?:alpha|beta|rc)\.\d+)?)$/i)
  end

  def install
    targets = File.readlines("algodown/built-targets.txt", chomp: true)
    system "sh", "algodown/build.sh", "compiler", libexec
    system "sh", "algodown/build.sh", "generators", libexec/"packs", *targets
    # The compiler follows this link and finds the packs beside the real program.
    bin.install_symlink libexec/"algodown"
    prefix.install "THIRD_PARTY_NOTICES.md"
  end

  test do
    (testpath/"first.md").write <<~MARKDOWN
      ---
      project: first
      ---

      ## Main

      1. Let *total* be 0.
      2. For each *i* from 1 to 4:
         1. Increase *total* by *i*.
      3. Print "Total:", *total*.
    MARKDOWN
    assert_equal "algodown #{version}", shell_output("#{bin}/algodown --version").chomp
    system bin/"algodown", "targets", "--require-installed"
    assert_match "Total: 10", shell_output("#{bin}/algodown run first.md --target bash -o out")
  end
end
