require "fileutils"
root, build, ctest, gcovr, gcov, config = ARGV
abort "expected coverage arguments" unless ARGV.length == 6
root, build = File.realpath(root), File.realpath(build)
abort "coverage requires separate build directory" if root == build
Dir.glob(File.join(build, "**", "*.gcda")).each { |path| File.delete(path) }
report = File.join(build, "coverage")
FileUtils.mkdir_p(report)
%w[index.html cobertura.xml].each { |name| FileUtils.rm_f(File.join(report, name)) }
abort "CTest failed" unless system(ctest, "--test-dir", build, "-C", config, "--output-on-failure", "--no-tests=error")
abort "gcovr failed" unless system(gcovr, "--root", root, "--gcov-executable", gcov,
  "--filter", Regexp.escape(root) + "/(src|include)/",
  "--html-details", File.join(report, "index.html"),
  "--xml", File.join(report, "cobertura.xml"), build)
