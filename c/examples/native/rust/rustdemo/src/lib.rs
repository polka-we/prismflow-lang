//! Example native module in Rust.   Build: cargo build --release   ->   target/release/librustdemo.so
//! Run: prismflow --native target/release program.pr      (program.pr:  m = from("rustdemo");  print(m.fib(30)) )
use prism_ext::{prism_module, Ctx, V};

fn fib(c: &Ctx, a: &[V]) -> V {
    let n = c.get_int(a[0]);
    if !(0..=90).contains(&n) { return c.error("fib(n): n must be in 0..90"); }
    let (mut x, mut y) = (0i64, 1i64);
    for _ in 0..n { let t = x + y; x = y; y = t; }
    c.int(x)
}
fn mean(c: &Ctx, a: &[V]) -> V {
    let v = c.floats(a[0]);
    if v.is_empty() { return c.error("mean([]): empty array"); }
    c.float(v.iter().sum::<f64>() / v.len() as f64)
}
fn reverse(c: &Ctx, a: &[V]) -> V { c.str(&c.get_str(a[0]).chars().rev().collect::<String>()) }
fn primes(c: &Ctx, a: &[V]) -> V {   /* sieve of Eratosthenes: primes(n) -> primes <= n */
    let n = c.get_int(a[0]);
    if !(0..=50_000_000).contains(&n) { return c.error("primes(n): n must be in 0..50000000"); }
    let n = n as usize;
    let mut s = vec![true; n + 1];
    let mut out: Vec<i64> = Vec::new();
    for i in 2..=n {
        if s[i] { out.push(i as i64); let mut j = i * i; while j <= n { s[j] = false; j += i; } }
    }
    c.from_ints(&out)
}
fn describe(c: &Ctx, a: &[V]) -> V {   /* describe(object) -> [key: kind, ...] */
    let o = c.object();
    for i in 0..c.len(a[0]) {
        let k = c.key_at(a[0], i);
        let kind = match c.kind(c.value_at(a[0], i)) { 2 => "int", 3 => "float", 4 => "string", 5 => "array", 6 => "object", _ => "other" };
        c.set_field(o, &k, c.str(kind));
    }
    o
}
fn boom(c: &Ctx, _a: &[V]) -> V { let v: Vec<i32> = Vec::new(); c.int(v[3] as i64) }   /* a panic becomes a RuntimeError */

prism_module! { "fib" => fib, "mean" => mean, "reverse" => reverse, "primes" => primes, "describe" => describe, "boom" => boom }
