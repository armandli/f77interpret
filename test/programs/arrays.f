      INTEGER N,M
      PARAMETER (N=3,M=2*N)
      REAL A(N,M),B(-1:1),X
      DOUBLE PRECISION D(0:M)
      INTEGER C(2,2,2,2),I,J,K,L
      CHARACTER*3 S(2,2),T
      CHARACTER*(*) MSG
      PARAMETER (MSG='it''s ok')
      COMPLEX Z(2)
      LOGICAL*1 F(3)
      INTEGER*1 I1(3)
      INTEGER*2 I2(3)
      INTEGER*8 I8(3)
      REAL PI
      PARAMETER (PI=3.14159265358979,X1=PI/4)
      DO 10 I=1,N
      DO 10 J=1,M
 10   A(I,J)=I*10+J
      PRINT *,A
      PRINT *,((A(I,J),J=1,M),I=1,N)
      DO 20 I=-1,1
 20   B(I)=I*PI
      PRINT *,B,X1
      DO 30 I=0,M
 30   D(I)=A(1,1)/(I+1)
      PRINT *,D
      DO 40 I=1,2
      DO 40 J=1,2
      DO 40 K=1,2
      DO 40 L=1,2
 40   C(I,J,K,L)=I*1000+J*100+K*10+L
      PRINT *,C
      S(1,1)='abc'
      S(2,1)='defg'
      S(1,2)='h'
      S(2,2)=S(1,1)(2:3)//S(2,1)(1:1)
      PRINT *,S,'|',S(2,1)(2:),S(1,1)(:2)
      I=2
      S(I,1)(I:I)='#'
      PRINT *,S(I,1),MSG,MSG(1:2)
      Z(1)=(1,2)
      Z(2)=Z(1)*Z(1)
      PRINT *,Z,A(2,3),A(I,I+1)
      DO 50 I=1,3
      F(I)=I.EQ.2
      I1(I)=I*50
      I2(I)=I*20000
 50   I8(I)=I*2000000000
      PRINT *,F,I1,I2,I8
      T='x'
      PRINT *,T//'y'//T,'z'
      IF (T.EQ.'x'.AND.'a'.LT.T) PRINT *,'cmp'
      END
