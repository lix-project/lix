lix_rs_files += files(
  'Cargo.toml',
  # keep-sorted start
  'src/base32.rs',
  'src/base64.rs',
  'src/errors.rs',
  'src/fetchers.rs',
  'src/fetchers/git.rs',
  'src/ffi_test.rs',
  'src/fs.rs',
  'src/futures.rs',
  'src/lib.rs',
  'src/machines.rs',
  'src/repl.rs',
  'src/sqlite.rs',
  'src/toml.rs',
  'src/url.rs',
  'src/users.rs',
  # keep-sorted end
)

# files included verbatim in src/lib.rs
lix_rs_files += files(
  '../legacy/buildenv.nix',
  '../legacy/unpack-channel.nix',
  '../libcmd/repl-overlays.nix',
  '../libexpr/fetchurl.nix',
  '../libexpr/imported-drv-to-derivation.nix',
  '../libexpr/primops/derivation.nix',
  '../nix/get-env.sh',
  '../../doc/manual/src/command-ref/files/profiles.md',
  '../../doc/manual/generate-manpage.nix',
)

lixrs_zngur_bridge = custom_target(
  command : [
    licxxbridge,
    'generate',
    '--in=@INPUT@',
    '--out-header=@OUTPUT0@',
    '--out-shared-header=@OUTPUT1@',
    '--out-impl=@OUTPUT2@',
    '--out-rs=@OUTPUT3@',
    '--out-deps=@DEPFILE@',
  ],
  input : files('main.zng'),
  output : [ '@BASENAME@.gen.hh', 'zngur.gen.hh', '@BASENAME@.gen.cc', '@PLAINNAME@.rs' ],
  depfile : '@PLAINNAME@.d',
  install : true,
  install_dir : [ includedir / 'lix/lix-rs', includedir / 'lix/lix-rs', false, false ],
)

liblix_generated_headers += [ lixrs_zngur_bridge[0], lixrs_zngur_bridge[1] ]
liblix_sources += lixrs_zngur_bridge[2]
lix_rs_generated_files += lixrs_zngur_bridge[3]

liblix_sources += files('utils.cc')

install_headers(
  files('utils.hh'),
  subdir : 'lix/lix-rs',
  preserve_path : true,
)
