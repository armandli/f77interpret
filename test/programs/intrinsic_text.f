      SUBROUTINE CH(C,N)
      CHARACTER*(*) C
      CHARACTER*(N) W
      CHARACTER*20 TRIM2,X
      W=C
      X=REPEAT(TRIM(C)//'-',N)
      PRINT*,TRIM(X),LEN(TRIM(W)),'|',TRIM(ADJUSTL(C(2:)))//'|'
      IF(TRIM(C).EQ.'AB') PRINT*,'EQ',LEN_TRIM(C//W)
      DO 1 I=1,LEN(C)
    1 IF(LGE(C(I:I),'A').AND.LLE(C(I:I),'Z')) C(I:I)=CHAR(ICHAR(C(I:I))
     & +32)
      PRINT*,C//'|',VERIFY(C,'abc'),
     & SCAN(C,' '),ICHAR(C(1:1)),INDEX(C,TRIM(C))
      END
      CHARACTER*6 S
      S='AB  '
      CALL CH(S,3)
      S='  QRS'
      CALL CH(S,5)
      END
