# NIST reader fixture

The National Institute of Standards and Technology created the source data. F. H. Kim, A. L. Pintar, J.-H. J. Scott and E. J. Garboczi published the dataset and evaluation paper in 2023. [Dataset](https://doi.org/10.18434/mds2-2846) · [Paper](https://doi.org/10.1115/1.4063170) · [NIST data terms](https://www.nist.gov/open/license)

Modified on 2026-11-30 for this project's reader tests. From the native TIFF images at z index 500, extracted x indices 512–543 and y indices 96–127 inclusive. Saved original pixel values x-fastest, with no rescaling or interpolation. The binary and label files contain unsigned 8-bit values. The reconstruction file contains little-endian unsigned 16-bit values. The source archive is training Reconstruction 1. The ROI was selected as a nonempty interior 32 × 32 tile. Source slice and derivative SHA-256 values are in the manifest. [Crop manifest](crop.json)
