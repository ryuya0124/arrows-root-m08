# arrows-root-m08 (com.ryuya.arrowsroot) 向け R8 ルール
# Shizuku UserService と AIDL インターフェースは別プロセスからリフレクション呼び出しされるため完全保持する

-keep class com.ryuya.arrowsroot.UserService { *; }
-keep class com.ryuya.arrowsroot.IUserService { *; }
-keep class com.ryuya.arrowsroot.IUserService$** { *; }

# Shizuku SDK / Binder / Provider 関連クラスを保持する
-keep class rikka.shizuku.** { *; }
-keep class moe.shizuku.** { *; }
-keep class * implements android.os.IInterface { *; }

# スタックトレースの行番号を保持し、障害解析を容易にする
-keepattributes SourceFile,LineNumberTable
