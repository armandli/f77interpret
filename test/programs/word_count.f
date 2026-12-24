C     Cuts a text into words, folds case, counts and sorts them
      PROGRAM WORDS
      PARAMETER (MAXW=40)
      CHARACTER*12 WORD(MAXW)
      INTEGER COUNT(MAXW)
      CHARACTER*60 LINE(5)
      CHARACTER*12 PAD
      LOGICAL VOWEL
      CHARACTER*1 CH
      VOWEL(CH)=INDEX('aeiou',CH).NE.0
      DATA LINE/'The quick brown fox jumps over the lazy dog; the dog',
     & 'sleeps.  A fox -- quick, sly -- is not a DOG,',' ',
     & 'but the brown Dog''s fox-hole (the 2nd) is A HOLE.',
     & '   THE END'/
      DATA NW/0/
      DO 10 I=1,5
   10 CALL CUT(LINE(I)(1:MAX(1,LEN_TRIM(LINE(I)))),WORD,COUNT,NW,MAXW)
      CALL SORT(WORD,COUNT,NW)
      DO 20 I=1,NW
   20 PRINT*,PAD(WORD(I)),COUNT(I),VOWEL(WORD(I)(1:1))
      PRINT*,'LONGEST ',LONGST(WORD,NW),' OF',NW
      NV=0
      DO 30 I=1,NW
      DO 30 J=1,LEN(WORD(I))
   30 IF (VOWEL(WORD(I)(J:J))) NV=NV+COUNT(I)
      PRINT*,NV,' VOWELS, ',ICHAR(WORD(1)(1:1)),LGT(WORD(2),WORD(1))
      END
      SUBROUTINE CUT(T,WORD,COUNT,NW,MAXW)
      CHARACTER*(*) T,WORD(MAXW)
      INTEGER COUNT(MAXW)
      CHARACTER*(LEN(WORD(1))) W
      CHARACTER*1 LOWER
      LAST=0
      DO 10 I=1,LEN(T)+1
        IF (I.LE.LEN(T)) THEN
          IF (LLE('a',LOWER(T(I:I))).AND.LGE('z',LOWER(T(I:I))))
     &    GO TO 10
        END IF
        IF (I.GT.LAST+1) THEN
          W=T(LAST+1:I-1)
          DO 5 J=1,LEN(W)
    5     W(J:J)=LOWER(W(J:J))
          CALL ENTER(W,WORD,COUNT,NW,MAXW)
        END IF
        LAST=I
   10 CONTINUE
      END
      CHARACTER*1 FUNCTION LOWER(C)
      CHARACTER*1 C
      LOWER=C
      IF (LGE(C,'A').AND.LLE(C,'Z'))
     & LOWER=CHAR(ICHAR(C)-ICHAR('A')+ICHAR('a'))
      END
      SUBROUTINE ENTER(W,WORD,COUNT,NW,MAXW)
      CHARACTER*(*) W,WORD(*)
      INTEGER COUNT(*)
      DO 10 I=1,NW
        IF (WORD(I).NE.W) GO TO 10
        COUNT(I)=COUNT(I)+1
        RETURN
   10 CONTINUE
      NW=MIN(NW+1,MAXW)
      WORD(NW)=W
      COUNT(NW)=1
      END
      SUBROUTINE SORT(WORD,COUNT,N)
      CHARACTER*(*) WORD(N)
      INTEGER COUNT(N)
      CHARACTER*(LEN(WORD(1))) T
      DO 20 I=2,N
        T=WORD(I)
        K=COUNT(I)
        DO 10 J=I-1,1,-1
          IF (COUNT(J).GT.K) GO TO 15
          IF (COUNT(J).EQ.K.AND.LLE(WORD(J),T)) GO TO 15
          WORD(J+1)=WORD(J)
   10   COUNT(J+1)=COUNT(J)
        J=0
   15   WORD(J+1)=T
   20 COUNT(J+1)=K
      END
      CHARACTER*(*) FUNCTION PAD(W)
      CHARACTER*(*) W
      N=INDEX(W//' ',' ')-1
      PAD=W(:N)//REPEAT('.',LEN(PAD)-N)
      END
      INTEGER FUNCTION LONGST(WORD,N)
      CHARACTER*(*) WORD(N)
      LONGST=0
      DO 10 I=1,N
   10 LONGST=MAX0(LONGST,INDEX(WORD(I)//' ',' ')-1)
      END
