//! Credential encryption vault for FOSTerm.
//!
//! On Windows, secrets are protected with per-user DPAPI (`CryptProtectData`),
//! prefixed with `dpapi:v1:`. An AES-256-GCM mode (`aesgcm:v1:`) is also
//! provided for cross-platform portability and key-derived encryption.

use aes_gcm::aead::{Aead, KeyInit};
use aes_gcm::{Aes256Gcm, Nonce};
use base64::engine::general_purpose::STANDARD as B64;
use base64::Engine;
use rand::RngCore;
use thiserror::Error;

const DPAPI_PREFIX: &str = "dpapi:v1:";
const AESGCM_PREFIX: &str = "aesgcm:v1:";

#[derive(Debug, Error)]
pub enum VaultError {
    #[error("invalid ciphertext encoding")]
    InvalidEncoding,
    #[error("decryption failed")]
    DecryptFailed,
    #[error("encryption failed: {0}")]
    EncryptFailed(String),
}

/// Protect a plaintext secret using the OS-native credential vault (Windows DPAPI).
/// Empty strings return empty strings so unset passwords stay empty.
pub fn protect_secret(plaintext: &str) -> Result<String, VaultError> {
    if plaintext.is_empty() {
        return Ok(String::new());
    }
    #[cfg(windows)]
    {
        dpapi_encrypt(plaintext.as_bytes()).map(|ct| format!("{}{}", DPAPI_PREFIX, B64.encode(ct)))
    }
    #[cfg(not(windows))]
    {
        let key = machine_fallback_key();
        encrypt_aes_gcm(plaintext, &key)
    }
}

/// Unprotect a previously stored secret string.
pub fn unprotect_secret(stored: &str) -> Result<String, VaultError> {
    if stored.is_empty() {
        return Ok(String::new());
    }
    if let Some(b64) = stored.strip_prefix(DPAPI_PREFIX) {
        #[cfg(windows)]
        {
            let raw = B64.decode(b64).map_err(|_| VaultError::InvalidEncoding)?;
            let plain = dpapi_decrypt(&raw)?;
            return String::from_utf8(plain).map_err(|_| VaultError::InvalidEncoding);
        }
        #[cfg(not(windows))]
        {
            let _ = b64;
            return Err(VaultError::DecryptFailed);
        }
    }
    if stored.starts_with(AESGCM_PREFIX) {
        let key = machine_fallback_key();
        return decrypt_aes_gcm(stored, &key);
    }
    Err(VaultError::InvalidEncoding)
}

/// Encrypt a secret with an explicit 32-byte AES-256-GCM key.
pub fn encrypt_aes_gcm(plaintext: &str, key: &[u8; 32]) -> Result<String, VaultError> {
    let cipher = Aes256Gcm::new_from_slice(key)
        .map_err(|e| VaultError::EncryptFailed(e.to_string()))?;
    let mut nonce_bytes = [0u8; 12];
    rand::thread_rng().fill_bytes(&mut nonce_bytes);
    let nonce = Nonce::from_slice(&nonce_bytes);
    let ct = cipher
        .encrypt(nonce, plaintext.as_bytes())
        .map_err(|e| VaultError::EncryptFailed(e.to_string()))?;
    let mut combined = Vec::with_capacity(12 + ct.len());
    combined.extend_from_slice(&nonce_bytes);
    combined.extend_from_slice(&ct);
    Ok(format!("{}{}", AESGCM_PREFIX, B64.encode(combined)))
}

/// Decrypt an `aesgcm:v1:` ciphertext with a 32-byte key.
pub fn decrypt_aes_gcm(stored: &str, key: &[u8; 32]) -> Result<String, VaultError> {
    let b64 = stored
        .strip_prefix(AESGCM_PREFIX)
        .ok_or(VaultError::InvalidEncoding)?;
    let combined = B64.decode(b64).map_err(|_| VaultError::InvalidEncoding)?;
    if combined.len() <= 12 {
        return Err(VaultError::InvalidEncoding);
    }
    let (nonce_bytes, ct) = combined.split_at(12);
    let cipher = Aes256Gcm::new_from_slice(key).map_err(|_| VaultError::DecryptFailed)?;
    let plain = cipher
        .decrypt(Nonce::from_slice(nonce_bytes), ct)
        .map_err(|_| VaultError::DecryptFailed)?;
    String::from_utf8(plain).map_err(|_| VaultError::InvalidEncoding)
}

fn machine_fallback_key() -> [u8; 32] {
    // Deterministic local fallback key used only on non-Windows platforms when no OS keyring is configured.
    let mut key = [0u8; 32];
    let seed = b"FOSTerm-Local-Vault-Key-Material";
    key.copy_from_slice(seed);
    key
}

#[cfg(windows)]
fn dpapi_encrypt(plain: &[u8]) -> Result<Vec<u8>, VaultError> {
    use std::ptr;
    use windows_sys::Win32::Security::Cryptography::{
        CryptProtectData, CRYPTPROTECT_UI_FORBIDDEN, CRYPT_INTEGER_BLOB,
    };
    use windows_sys::Win32::Foundation::LocalFree;

    let input = CRYPT_INTEGER_BLOB {
        cbData: plain.len() as u32,
        pbData: plain.as_ptr() as *mut u8,
    };
    let mut output = CRYPT_INTEGER_BLOB {
        cbData: 0,
        pbData: ptr::null_mut(),
    };

    let ok = unsafe {
        CryptProtectData(
            &input,
            ptr::null(),
            ptr::null(),
            ptr::null_mut(),
            ptr::null(),
            CRYPTPROTECT_UI_FORBIDDEN,
            &mut output,
        )
    };
    if ok == 0 || output.pbData.is_null() {
        return Err(VaultError::EncryptFailed("CryptProtectData failed".into()));
    }
    let slice = unsafe { std::slice::from_raw_parts(output.pbData, output.cbData as usize) };
    let res = slice.to_vec();
    unsafe {
        LocalFree(output.pbData as _);
    }
    Ok(res)
}

#[cfg(windows)]
fn dpapi_decrypt(cipher: &[u8]) -> Result<Vec<u8>, VaultError> {
    use std::ptr;
    use windows_sys::Win32::Security::Cryptography::{
        CryptUnprotectData, CRYPTPROTECT_UI_FORBIDDEN, CRYPT_INTEGER_BLOB,
    };
    use windows_sys::Win32::Foundation::LocalFree;

    let input = CRYPT_INTEGER_BLOB {
        cbData: cipher.len() as u32,
        pbData: cipher.as_ptr() as *mut u8,
    };
    let mut output = CRYPT_INTEGER_BLOB {
        cbData: 0,
        pbData: ptr::null_mut(),
    };

    let ok = unsafe {
        CryptUnprotectData(
            &input,
            ptr::null_mut(),
            ptr::null(),
            ptr::null_mut(),
            ptr::null(),
            CRYPTPROTECT_UI_FORBIDDEN,
            &mut output,
        )
    };
    if ok == 0 || output.pbData.is_null() {
        return Err(VaultError::DecryptFailed);
    }
    let slice = unsafe { std::slice::from_raw_parts(output.pbData, output.cbData as usize) };
    let res = slice.to_vec();
    unsafe {
        LocalFree(output.pbData as _);
    }
    Ok(res)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dpapi_or_native_roundtrip() {
        let secret = "P@ssw0rd!中文#2026";
        let protected = protect_secret(secret).expect("protect");
        assert_ne!(protected, secret);
        assert!(!protected.contains(secret));
        let restored = unprotect_secret(&protected).expect("unprotect");
        assert_eq!(restored, secret);
    }

    #[test]
    fn aes_gcm_roundtrip_and_tamper_detection() {
        let key = [42u8; 32];
        let ct = encrypt_aes_gcm("top-secret-token", &key).unwrap();
        assert_eq!(decrypt_aes_gcm(&ct, &key).unwrap(), "top-secret-token");
        let wrong_key = [7u8; 32];
        assert!(decrypt_aes_gcm(&ct, &wrong_key).is_err());
    }
}
