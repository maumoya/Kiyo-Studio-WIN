# age-bench (LOOK AGE on Windows)

Fits and measures LOOK AGE (`age.h`) on the FairFace face pictures (CC BY 4.0, Kärkkäinen and Joo, WACV 2021).
It never sees user frames. There is no new model file: the features come from the admitted
`face_landmark_detector.onnx` mesh plus plain image math, and only the fitted numbers (`age-weights.h`) ship.

```bat
build.cmd
age-bench extract C:\kiyo-models\p fairface_label_train.csv D:\fairface train.tsv
age-bench extract C:\kiyo-models\p fairface_label_val.csv   D:\fairface val.tsv
age-bench fit train.tsv ..\..\age-weights.h
build.cmd
age-bench eval val.tsv
```

The bins, lambdas and report match the Mac's `extras/age-bench`, so the two MAE numbers compare. Per the FairFace
admission, the data is fetched pinned to its SHA-256s, used once, and deleted after the fit.
