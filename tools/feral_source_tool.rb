require "json"
operation, root, build = ARGV
abort "expected operation, source root and build directory" unless ARGV.length == 3
root = File.realpath(root)
build = File.realpath(build)
roots = %w[src include tests].map { |dir| File.join(root, dir) }
owned = ->(path) { roots.any? { |dir| path.start_with?(dir + File::SEPARATOR) } }
files = roots.flat_map { |dir| Dir.glob(File.join(dir, "**", "*.{c,cc,cpp,cxx,h,hh,hpp,hxx}")) }
             .select { |path| File.file?(path) && owned.call(File.realpath(path)) }.uniq.sort
case operation
when "format", "format-check"
  abort "no first-party source files" if files.empty?
  flags = operation == "format" ? ["-i"] : ["--dry-run", "--Werror"]
  files.each_slice(64) do |batch|
    abort "#{operation} failed" unless system("clang-format", *flags, *batch)
  end
when "lint"
  database = JSON.parse(File.binread(File.join(build, "compile_commands.json")))
  units = database.filter_map do |entry|
    path = File.expand_path(entry.fetch("file"), entry.fetch("directory"))
    File.realpath(path) if File.file?(path) && owned.call(File.realpath(path))
  end.uniq.sort
  abort "no first-party translation units" if units.empty?
  units.each do |unit|
    abort "lint failed" unless system("clang-tidy", "-p", build, "--warnings-as-errors=*", unit)
  end
else
  abort "unknown source operation"
end
