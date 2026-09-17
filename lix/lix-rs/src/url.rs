use std::{
    collections::HashMap,
    ffi::{OsStr, OsString},
    os::unix::ffi::OsStrExt,
};

use rootcause::{prelude::IteratorExt, report, Report};
use url::Url;

pub fn parse_url(url: &str) -> Result<Url, Report> {
    Ok(Url::parse(url)?)
}

/// Although that's not really standardized anywhere, a number of tools
/// use a scheme in the form `x+y` in urls, where `y` is the "transport layer"
/// scheme, and `x` is the "application layer" scheme.
///
/// For example git uses `git+https` to designate remotes using a Git
/// protocol over https.
#[derive(Debug, Eq, PartialEq)]
pub struct ParsedUrlScheme {
    pub application: Option<String>,
    pub transport: String,
}

impl From<&str> for ParsedUrlScheme {
    fn from(value: &str) -> Self {
        let (application, transport) = value
            .split_once("+")
            .map(|(a, t)| (Some(a.to_string()), t.to_string()))
            .unwrap_or_else(|| (None, value.to_string()));
        Self {
            application,
            transport,
        }
    }
}

pub trait UrlExt {
    /// The base of the url. I.e. the Url without query and fragment.
    fn base_str(&self) -> String;
    /// Map of the query parameters, with its escapes decoded.
    /// If the query contains bad escape sequences, a Report is returned.
    fn query_map(&self) -> Result<HashMap<OsString, Option<OsString>>, Report>;
    /// Path of the url, with its escapes decoded.
    fn path_decoded(&self) -> OsString;
    /// Fragment of the url, with its escapes decoded.
    fn fragment_decoded(&self) -> Option<OsString>;
    /// Scheme parsed into application and transport
    fn parsed_scheme(&self) -> ParsedUrlScheme;
}

impl UrlExt for Url {
    fn base_str(&self) -> String {
        let mut new_url = self.clone();
        new_url.set_query(None);
        new_url.set_fragment(None);
        new_url.to_string()
    }

    fn query_map(&self) -> Result<HashMap<OsString, Option<OsString>>, Report> {
        match self.query() {
            Some(q) if !q.is_empty() => decode_query(q),
            _ => Ok(HashMap::new()),
        }
    }

    fn path_decoded(&self) -> OsString {
        percent_decode(self.path())
    }

    fn fragment_decoded(&self) -> Option<OsString> {
        self.fragment().map(percent_decode)
    }

    fn parsed_scheme(&self) -> ParsedUrlScheme {
        self.scheme().into()
    }
}

pub fn percent_decode(data: &str) -> OsString {
    OsStr::from_bytes(&urlencoding::decode_binary(data.as_bytes())).into()
}

pub fn percent_encode(data: &OsStr) -> String {
    urlencoding::encode_binary(data.as_encoded_bytes()).to_string()
}

pub fn decode_query(query: &str) -> Result<HashMap<OsString, Option<OsString>>, Report> {
    // ooookay, this is cursed AF, because everything in this codebase has to be,
    // the url.query_pairs function decodes `+` to space as it should
    // but we cannot use it for lix, because (of course we can't) we rely on it not being decoded due to narHashes sometimes being passed *non-percent-encoded* so includeing `+` symbols, which we must not decode, because otherwise hashes break.
    // The urlencoding::decode function *does not* decode the `+` so we basically do the parsing of the query into its components here and then pass it there.
    query
        .split("&")
        .map(|pair| pair.splitn(2, "="))
        .map(|mut split| {
            Ok((
                split.next().ok_or_else(|| report!("Missing key in url query"))?,
                split.next(),
            ))
        })
        .filter(|res| match &res {
            Ok((k, _)) => !k.is_empty(),
            Err(_) => true,
        })
        .map(|res: Result<_, Report>| {
            res.map(|(key, value)| (percent_decode(key), value.map(percent_decode)))
        })
        .collect_reports()
        .map_err(|e| e.context("Decoding URL Query"))
        .map_err(|e: Report<_>| e.into_dynamic())
}

#[cfg(test)]
mod test {
    use super::*;

    #[test]
    fn query() {
        let url = Url::parse("http://lix.systems/?k1=v1&k2=%26v2&k3=%23v3&k+more=v+more").unwrap();
        let qm = url.query_map().unwrap();
        assert_eq!(
            qm,
            vec![("k1", "v1"), ("k2", "&v2"), ("k3", "#v3"), ("k+more", "v+more")]
                .into_iter()
                .map(|(k, v)| (k.to_string().into(), Some(v.to_string().into())))
                .collect(),
        );
    }

    #[test]
    fn empty_query() {
        let url = Url::parse("https://lix.systems/something").unwrap();
        let qm = url.query_map().unwrap();
        assert_eq!(qm, HashMap::new());
    }

    #[test]
    fn empty_value() {
        let url = Url::parse("git+file://lix.systems/foo?bar").unwrap();
        let qm = url.query_map().unwrap();
        assert_eq!(
            qm,
            vec![("bar".to_string().into(), None.into())]
                .into_iter()
                .collect()
        );
        assert_eq!(url.to_string(), "git+file://lix.systems/foo?bar");
    }

    #[test]
    fn double_equals() {
        let url = Url::parse("https://fops.cute/?k1=v1=v2").unwrap();
        let qm = url.query_map().unwrap();
        assert_eq!(
            qm,
            vec![("k1".to_string().into(), Some("v1=v2".to_string().into()))]
                .into_iter()
                .collect()
        );
    }

    mod scheme {
        use super::*;

        #[test]
        fn https() {
            let expected = ParsedUrlScheme {
                application: None,
                transport: "https".to_string(),
            };

            assert_eq!(ParsedUrlScheme::from("https"), expected);
        }

        #[test]
        fn git_https() {
            let expected = ParsedUrlScheme {
                application: Some("git".to_string()),
                transport: "https".to_string(),
            };

            assert_eq!(ParsedUrlScheme::from("git+https"), expected);
        }

        #[test]
        fn git_https_smt() {
            let expected = ParsedUrlScheme {
                application: Some("git".to_string()),
                transport: "https+something".to_string(),
            };

            assert_eq!(ParsedUrlScheme::from("git+https+something"), expected);
        }

        #[test]
        fn emtpy_str() {
            let expected = ParsedUrlScheme {
                application: None,
                transport: "".to_string(),
            };

            assert_eq!(ParsedUrlScheme::from(""), expected);
        }

        #[test]
        fn emtpy_application() {
            let expected = ParsedUrlScheme {
                application: Some("".to_string()),
                transport: "https".to_string(),
            };

            assert_eq!(ParsedUrlScheme::from("+https"), expected);
        }

        #[test]
        fn emtpy_transport() {
            let expected = ParsedUrlScheme {
                application: Some("git".to_string()),
                transport: "".to_string(),
            };

            assert_eq!(ParsedUrlScheme::from("git+"), expected);
        }
    }
}
