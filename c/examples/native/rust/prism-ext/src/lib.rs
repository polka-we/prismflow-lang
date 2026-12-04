//! Native modules for Prismflow in Rust (ABI version 1, mirrors `include/prism_ext.h`).
//!
//! ```ignore
//! use prism_ext::{prism_module, Ctx, V};
//! fn add(c: &Ctx, a: &[V]) -> V { c.int(c.get_int(a[0]) + c.get_int(a[1])) }
//! prism_module! { "add" => add }
//! ```
//! Build as a `cdylib`, put the `.so` into the native folder, run `prismflow --native DIR program.pr`.
//! A wrong type or index never panics or crashes: the host remembers the first problem and the call
//! becomes a Prismflow RuntimeError. A Rust panic is caught and reported the same way.
use std::os::raw::{c_char, c_int};

pub const ABI: u32 = 1;
/// Handle of a value; valid only during one call; 0 is none.
pub type V = i32;

pub const K_NONE: i32 = 0;
pub const K_BOOL: i32 = 1;
pub const K_INT: i32 = 2;
pub const K_FLOAT: i32 = 3;
pub const K_STR: i32 = 4;
pub const K_ARRAY: i32 = 5;
pub const K_OBJECT: i32 = 6;
pub const K_ERROR: i32 = 7;
pub const K_OTHER: i32 = 8;

#[repr(C)] pub struct RawCtx { _p: [u8; 0] }
#[repr(C)] pub struct RawReg { _p: [u8; 0] }
pub type RawFn = extern "C" fn(*mut RawCtx, c_int, *const V) -> V;

#[repr(C)]
pub struct Host {
    pub abi: u32,
    pub size: u32,
    pub add_fn: extern "C" fn(*mut RawReg, *const c_char, RawFn) -> c_int,
    pub add_int: extern "C" fn(*mut RawReg, *const c_char, i64) -> c_int,
    pub add_float: extern "C" fn(*mut RawReg, *const c_char, f64) -> c_int,
    pub add_str: extern "C" fn(*mut RawReg, *const c_char, *const c_char) -> c_int,
    pub kind: extern "C" fn(*mut RawCtx, V) -> c_int,
    pub get_bool: extern "C" fn(*mut RawCtx, V) -> c_int,
    pub get_int: extern "C" fn(*mut RawCtx, V) -> i64,
    pub get_float: extern "C" fn(*mut RawCtx, V) -> f64,
    pub get_str: extern "C" fn(*mut RawCtx, V, *mut usize) -> *const c_char,
    pub length: extern "C" fn(*mut RawCtx, V) -> usize,
    pub index: extern "C" fn(*mut RawCtx, V, usize) -> V,
    pub field: extern "C" fn(*mut RawCtx, V, *const c_char) -> V,
    pub key_at: extern "C" fn(*mut RawCtx, V, usize, *mut usize) -> *const c_char,
    pub value_at: extern "C" fn(*mut RawCtx, V, usize) -> V,
    pub read_floats: extern "C" fn(*mut RawCtx, V, *mut f64, usize) -> usize,
    pub read_ints: extern "C" fn(*mut RawCtx, V, *mut i64, usize) -> usize,
    pub mk_bool: extern "C" fn(*mut RawCtx, c_int) -> V,
    pub mk_int: extern "C" fn(*mut RawCtx, i64) -> V,
    pub mk_float: extern "C" fn(*mut RawCtx, f64) -> V,
    pub mk_str: extern "C" fn(*mut RawCtx, *const c_char, usize) -> V,
    pub mk_array: extern "C" fn(*mut RawCtx, usize) -> V,
    pub mk_object: extern "C" fn(*mut RawCtx) -> V,
    pub mk_error: extern "C" fn(*mut RawCtx, *const c_char) -> V,
    pub mk_floats: extern "C" fn(*mut RawCtx, *const f64, usize) -> V,
    pub mk_ints: extern "C" fn(*mut RawCtx, *const i64, usize) -> V,
    pub push: extern "C" fn(*mut RawCtx, V, V) -> c_int,
    pub set_field: extern "C" fn(*mut RawCtx, V, *const c_char, V) -> c_int,
    pub fail: extern "C" fn(*mut RawCtx, *const c_char),
}

fn cstring(s: &str) -> std::ffi::CString {
    std::ffi::CString::new(s.replace('\0', " ")).unwrap()
}

/// One call into the module.
pub struct Ctx {
    raw: *mut RawCtx,
    host: &'static Host,
}

impl Ctx {
    #[doc(hidden)]
    pub unsafe fn new(raw: *mut RawCtx, host: &'static Host) -> Ctx { Ctx { raw, host } }
    #[doc(hidden)]
    pub fn raw_fail(&self, msg: &str) { let m = cstring(msg); (self.host.fail)(self.raw, m.as_ptr()); }

    pub fn kind(&self, v: V) -> i32 { (self.host.kind)(self.raw, v) }
    pub fn get_bool(&self, v: V) -> bool { (self.host.get_bool)(self.raw, v) != 0 }
    pub fn get_int(&self, v: V) -> i64 { (self.host.get_int)(self.raw, v) }
    /// Accepts int and float.
    pub fn get_float(&self, v: V) -> f64 { (self.host.get_float)(self.raw, v) }
    /// Raw UTF-8 bytes (borrowed from the interpreter, valid during the call).
    pub fn get_bytes(&self, v: V) -> &[u8] {
        let mut n: usize = 0;
        let p = (self.host.get_str)(self.raw, v, &mut n);
        if p.is_null() || n == 0 { &[] } else { unsafe { std::slice::from_raw_parts(p as *const u8, n) } }
    }
    pub fn get_str(&self, v: V) -> String { String::from_utf8_lossy(self.get_bytes(v)).into_owned() }
    /// Array items, object fields or string bytes.
    pub fn len(&self, v: V) -> usize { (self.host.length)(self.raw, v) }
    pub fn get(&self, arr: V, i: usize) -> V { (self.host.index)(self.raw, arr, i) }
    /// Field of an object; 0 (none) if missing.
    pub fn field(&self, obj: V, name: &str) -> V { let c = cstring(name); (self.host.field)(self.raw, obj, c.as_ptr()) }
    pub fn key_at(&self, obj: V, i: usize) -> String {
        let mut n: usize = 0;
        let p = (self.host.key_at)(self.raw, obj, i, &mut n);
        if p.is_null() || n == 0 { String::new() } else { String::from_utf8_lossy(unsafe { std::slice::from_raw_parts(p as *const u8, n) }).into_owned() }
    }
    pub fn value_at(&self, obj: V, i: usize) -> V { (self.host.value_at)(self.raw, obj, i) }
    /// Whole numeric array as Vec<f64> (fast for compact arrays).
    pub fn floats(&self, arr: V) -> Vec<f64> {
        let n = self.len(arr);
        let mut v = vec![0.0f64; n];
        (self.host.read_floats)(self.raw, arr, v.as_mut_ptr(), n);
        v
    }
    pub fn ints(&self, arr: V) -> Vec<i64> {
        let n = self.len(arr);
        let mut v = vec![0i64; n];
        (self.host.read_ints)(self.raw, arr, v.as_mut_ptr(), n);
        v
    }

    pub fn none(&self) -> V { 0 }
    pub fn bool(&self, b: bool) -> V { (self.host.mk_bool)(self.raw, b as c_int) }
    pub fn int(&self, x: i64) -> V { (self.host.mk_int)(self.raw, x) }
    pub fn float(&self, x: f64) -> V { (self.host.mk_float)(self.raw, x) }
    pub fn str(&self, s: &str) -> V { (self.host.mk_str)(self.raw, s.as_ptr() as *const c_char, s.len()) }
    pub fn array(&self, cap: usize) -> V { (self.host.mk_array)(self.raw, cap) }
    pub fn object(&self) -> V { (self.host.mk_object)(self.raw) }
    /// An error VALUE (errors are values in Prismflow); the caller can check it or use .catch_error.
    pub fn error(&self, msg: &str) -> V { let c = cstring(msg); (self.host.mk_error)(self.raw, c.as_ptr()) }
    pub fn from_floats(&self, v: &[f64]) -> V { (self.host.mk_floats)(self.raw, v.as_ptr(), v.len()) }
    pub fn from_ints(&self, v: &[i64]) -> V { (self.host.mk_ints)(self.raw, v.as_ptr(), v.len()) }
    pub fn push(&self, arr: V, x: V) { (self.host.push)(self.raw, arr, x); }
    pub fn set_field(&self, obj: V, name: &str, x: V) { let c = cstring(name); (self.host.set_field)(self.raw, obj, c.as_ptr(), x); }
    /// Turn the whole call into a RuntimeError.
    pub fn fail(&self, msg: &str) { self.raw_fail(msg); }
}

/// Registration handle (used by `prism_module!`).
pub struct Reg {
    raw: *mut RawReg,
    host: &'static Host,
}
impl Reg {
    #[doc(hidden)]
    pub unsafe fn new(raw: *mut RawReg, host: &'static Host) -> Reg { Reg { raw, host } }
    pub fn add_fn(&self, name: &str, f: RawFn) { let c = cstring(name); (self.host.add_fn)(self.raw, c.as_ptr(), f); }
    pub fn add_int(&self, name: &str, v: i64) { let c = cstring(name); (self.host.add_int)(self.raw, c.as_ptr(), v); }
    pub fn add_float(&self, name: &str, v: f64) { let c = cstring(name); (self.host.add_float)(self.raw, c.as_ptr(), v); }
    pub fn add_str(&self, name: &str, v: &str) { let c = cstring(name); let d = cstring(v); (self.host.add_str)(self.raw, c.as_ptr(), d.as_ptr()); }
}

#[doc(hidden)]
pub fn call_guarded(raw: *mut RawCtx, argc: c_int, argv: *const V, host: &'static Host, f: fn(&Ctx, &[V]) -> V) -> V {
    let ctx = unsafe { Ctx::new(raw, host) };
    let args: &[V] = if argc <= 0 || argv.is_null() { &[] } else { unsafe { std::slice::from_raw_parts(argv, argc as usize) } };
    match std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| f(&ctx, args))) {
        Ok(v) => v,
        Err(e) => {
            let msg = if let Some(s) = e.downcast_ref::<&str>() { s.to_string() } else if let Some(s) = e.downcast_ref::<String>() { s.clone() } else { "panic".to_string() };
            ctx.raw_fail(&format!("Rust panic: {}", msg));
            0
        }
    }
}

#[doc(hidden)]
pub static HOST: std::sync::atomic::AtomicPtr<Host> = std::sync::atomic::AtomicPtr::new(std::ptr::null_mut());
#[doc(hidden)]
pub fn host() -> &'static Host { unsafe { &*HOST.load(std::sync::atomic::Ordering::Relaxed) } }

/// Declares the module: `prism_module! { "name" => function, ...; consts { "NAME" => int 1, "PI" => float 3.14, "VER" => str "1" } }`.
/// Each function has the type `fn(&Ctx, &[V]) -> V`.
#[macro_export]
macro_rules! prism_module {
    ( $( $name:literal => $f:path ),* $(,)? ) => {
        #[no_mangle]
        pub extern "C" fn prism_module_init(host: *const $crate::Host, reg: *mut $crate::RawReg) -> i32 {
            if host.is_null() { return 1; }
            let host_ref: &'static $crate::Host = unsafe { &*host };
            if host_ref.abi != $crate::ABI { return 1; }
            $crate::HOST.store(host as *mut $crate::Host, std::sync::atomic::Ordering::Relaxed);
            let r = unsafe { $crate::Reg::new(reg, host_ref) };
            $(
                {
                    extern "C" fn tramp(c: *mut $crate::RawCtx, n: std::os::raw::c_int, a: *const $crate::V) -> $crate::V {
                        $crate::call_guarded(c, n, a, $crate::host(), $f)
                    }
                    r.add_fn($name, tramp);
                }
            )*
            let _ = &r;
            0
        }
    };
}
